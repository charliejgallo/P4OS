/*
 * P4OS - ScummVM: the module's side of svm_api.h.
 *
 * start() runs ScummVM's own main (base/main.cpp, scummvm_main) in a thread
 * of the module's, with the game's target from the configuration file; the
 * app takes the frames and hands in the input through the functions below,
 * from LVGL's thread. detect() names the games of a folder with ScummVM's
 * detection, without starting the backend's screen or sound.
 *
 * ScummVM's exits: error() ends in OSystem::fatalError() and a few places
 * call exit() (built as svm_exit, see the build): both jump back to the
 * thread's start with longjmp, the game is reported FAILED and what it held
 * is let go as far as it can be. The firmware does not run a module's
 * constructors or its static destructors: svm_rt_init() and svm_rt_fini()
 * (rt/, board only) do.
 */
#define FORBIDDEN_SYMBOL_ALLOW_ALL

#include "p4os_port.h"

#include "base/main.h"
#include "base/plugins.h"
#include "common/config-manager.h"
#include "common/debug-channels.h"
#include "common/fs.h"
#include "common/osd_message_queue.h"
#include "common/str.h"
#include "engines/metaengine.h"
#include "graphics/cursorman.h"
#include "graphics/fontman.h"
#include "gui/gui-manager.h"
#include "audio/musicplugin.h"

#include "aos_hal.h"

#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#ifndef SVM_ENGINES
#define SVM_ENGINES "*"
#endif

extern "C" void svm_rt_init(void);
extern "C" void svm_rt_fini(void);

P4Shared g_p4;
jmp_buf g_p4_exit;
volatile int g_p4_exit_code;

static volatile int s_state = SVM_ST_IDLE;
static volatile bool s_thread_done = true;
static char s_error[160];
static char s_ini[192];
static char s_target[64];
static svm_opts_t s_opts;
static OSystem_P4OS *s_sys;
static uint32 s_frames_made;

/* ---- shared helpers ---- */

void p4_lock() {
	if (g_p4.lock)
		aos_hal_mutex_lock(g_p4.lock);
}

void p4_unlock() {
	if (g_p4.lock)
		aos_hal_mutex_unlock(g_p4.lock);
}

void p4_log(const char *fmt, ...) {
	char line[200];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(line, sizeof line, fmt, ap);
	va_end(ap);
	size_t n = strlen(line);
	while (n && (line[n - 1] == '\n' || line[n - 1] == '\r'))
		line[--n] = 0;
	if (!n)
		return;
	if (g_p4.host && g_p4.host->log)
		g_p4.host->log(line);
	else
		aos_hal_log("scummvm", "%s", line);
}

/* svm_exit: what ScummVM's exit() calls are built as */
extern "C" void svm_exit(int code) {
	g_p4_exit_code = code ? code : 0;
	longjmp(g_p4_exit, 1);
}

bool p4_pop_event(svm_event_t *ev) {
	bool got = false;
	p4_lock();
	if (g_p4.qhead != g_p4.qtail) {
		*ev = g_p4.q[g_p4.qtail];
		g_p4.qtail = (g_p4.qtail + 1) % ARRAYSIZE(g_p4.q);
		got = true;
	}
	p4_unlock();
	return got;
}

void p4_wait_unpaused() {
	while (g_p4.paused && !g_p4.quitAsked)
		aos_hal_sleep_ms(20);
}

/* ---- frames ---- */

static void frames_free() {
	for (int i = 0; i < 3; i++) {
		free(g_p4.fr.buf[i]);
		g_p4.fr.buf[i] = nullptr;
	}
	g_p4.fr.cap = 0;
	g_p4.fr.ready = g_p4.fr.shown = -1;
}

uint16 *p4_frame_begin(int w, int h, int *slot) {
	size_t need = (size_t)w * h;
	p4_lock();
	if (need > g_p4.fr.cap) {
		// a bigger picture: every buffer anew, while the app holds none
		if (g_p4.fr.shown >= 0) {
			p4_unlock();
			return nullptr;
		}
		frames_free();
		for (int i = 0; i < 3; i++) {
			g_p4.fr.buf[i] = (uint16 *)malloc(need * 2);
			if (!g_p4.fr.buf[i]) {
				frames_free();
				p4_unlock();
				p4_log("no memory for frames of %dx%d", w, h);
				return nullptr;
			}
		}
		g_p4.fr.cap = need;
	}
	int s = -1;
	for (int i = 0; i < 3; i++) {
		if (i != g_p4.fr.ready && i != g_p4.fr.shown) {
			s = i;
			break;
		}
	}
	p4_unlock();
	*slot = s;
	return s >= 0 ? g_p4.fr.buf[s] : nullptr;
}

void p4_frame_end(int slot, int w, int h, int mx, int my, bool overlay, bool cursor) {
	p4_lock();
	g_p4.fr.w[slot] = w;
	g_p4.fr.h[slot] = h;
	g_p4.fr.mx[slot] = mx;
	g_p4.fr.my[slot] = my;
	g_p4.fr.overlay[slot] = overlay;
	g_p4.fr.cursor[slot] = cursor;
	g_p4.fr.ready = slot;
	g_p4.fr.seq++;
	s_frames_made++;
	p4_unlock();
}

/* ---- the table ---- */

static void m_init(const svm_host_t *host) {
	g_p4.host = host;
	if (!g_p4.lock)
		g_p4.lock = host->mutex_get();
	g_p4.fr.ready = g_p4.fr.shown = -1;
}

static void dir_of(const char *path, char *out, size_t len) {
	snprintf(out, len, "%s", path);
	char *s = strrchr(out, '/');
	if (s && s != out)
		*s = 0;
}

static void copy_str(char *dst, size_t len, const Common::String &s) {
	snprintf(dst, len, "%s", s.c_str());
}

/* the managers ScummVM's main would let go at its end, for a detection */
static void destroy_singletons() {
	PluginManager::destroy();
	GUI::GuiManager::destroy();
	Common::ConfigManager::destroy();
	Common::DebugManager::destroy();
	Common::OSDMessageQueue::destroy();
	Common::SearchManager::destroy();
	MusicManager::destroy();
	Graphics::CursorManager::destroy();
	Graphics::FontManager::destroy();
	EngineManager::destroy();
}

static int m_detect(const char *ini, const char *dir, const char *lang, svm_found_t *out, int max) {
	int n = 0;
	char cwd[192];
	dir_of(ini, cwd, sizeof cwd);
	svm_rt_init();
	OSystem_P4OS *sys = new OSystem_P4OS(cwd, ini);
	g_system = sys;
	if (setjmp(g_p4_exit) != 0) {
		p4_log("detection of %s stopped (%d)", dir, g_p4_exit_code);
		g_system = nullptr;
		return 0;
	}
	ConfMan.loadConfigFile(Common::Path(ini, '/'), Common::Path());
	PluginManager::instance().init();
	PluginManager::instance().loadAllPlugins();
	PluginManager::instance().loadDetectionPlugin();

	Common::FSNode node(Common::Path(dir, '/'));
	Common::FSList files;
	if (node.getChildren(files, Common::FSNode::kListAll)) {
		DetectionResults res = EngineMan.detectGames(files);
		DetectedGames games = res.listRecognizedGames();
		if (games.empty())
			games = res.listDetectedGames();
		Common::String path = node.getPath().toString('/');
		// the game in the person's language, else English, else the first
		int pick = -1;
		for (int pass = 0; pass < 3 && pick < 0; pass++) {
			for (uint i = 0; i < games.size(); i++) {
				if (!games[i].canBeAdded)
					continue;
				const char *code = Common::getLanguageCode(games[i].language);
				if (pass == 2 || (pass == 0 && lang && code && !scumm_strnicmp(code, lang, 2)) ||
				    (pass == 1 && code && !scumm_strnicmp(code, "en", 2))) {
					pick = (int)i;
					break;
				}
			}
		}
		for (uint i = pick < 0 ? games.size() : (uint)pick; i < games.size() && n < max; i++) {
			const DetectedGame &g = games[i];
			// already a target for this folder and game: keep it (its
			// options and saves go with its name)
			Common::String target;
			const Common::ConfigManager::DomainMap &dm = ConfMan.getGameDomains();
			for (Common::ConfigManager::DomainMap::const_iterator it = dm.begin(); it != dm.end(); ++it) {
				const Common::ConfigManager::Domain &d = it->_value;
				if (d.getValOrDefault("path") == path && d.getValOrDefault("gameid") == g.gameId) {
					target = it->_key;
					break;
				}
			}
			if (target.empty())
				target = EngineMan.createTargetForGame(g);
			svm_found_t &f = out[n++];
			memset(&f, 0, sizeof f);
			copy_str(f.target, sizeof f.target, target);
			copy_str(f.gameid, sizeof f.gameid, g.gameId);
			copy_str(f.engine, sizeof f.engine, g.engineId);
			copy_str(f.desc, sizeof f.desc, g.description);
			copy_str(f.lang, sizeof f.lang, Common::getLanguageCode(g.language));
			copy_str(f.platform, sizeof f.platform, Common::getPlatformCode(g.platform));
			break;
		}
		ConfMan.flushToDisk();
	}
	destroy_singletons();
	g_system = nullptr;
	delete sys;
	return n;
}

static void put_setting(Common::StringMap &m, const char *k, int v) {
	m[k] = Common::String::format("%d", v);
}

static void engine_main(void *arg) {
	if (setjmp(g_p4_exit) == 0) {
		char cfg[220];
		snprintf(cfg, sizeof cfg, "--config=%s", s_ini);
		const char *argv[] = { "scummvm", cfg, s_target, nullptr };
		s_state = SVM_ST_RUNNING;
		int rc = scummvm_main(3, argv);
		if (rc != 0 && !s_error[0])
			snprintf(s_error, sizeof s_error, "ScummVM %d", rc);
		p4_log("game ended (%d)", rc);
		g_system->destroy();
		g_system = nullptr;
		s_sys = nullptr;
		s_state = rc == 0 ? SVM_ST_ENDED : SVM_ST_FAILED;
	} else {
		// error() or exit(): what is half done stays where it is; the
		// sound and the timers, which would run on into the module's code,
		// stop now
		p4_log("game stopped (%d)", g_p4_exit_code);
		if (s_sys) {
			s_sys->stopTimers();
			if (s_sys->getMixerManager())
				((P4Mixer *)s_sys->getMixerManager())->close();
		}
		aos_hal_snd_close();
		g_system = nullptr;
		s_sys = nullptr;
		if (!s_error[0])
			snprintf(s_error, sizeof s_error, "%s", g_p4_exit_code ? "error" : "");
		s_state = g_p4_exit_code ? SVM_ST_FAILED : SVM_ST_ENDED;
	}
	s_thread_done = true;
}

static bool m_start(const char *ini, const char *target, const svm_opts_t *opts) {
	if (!s_thread_done)
		return false;
	snprintf(s_ini, sizeof s_ini, "%s", ini);
	snprintf(s_target, sizeof s_target, "%s", target);
	s_opts = *opts;
	s_error[0] = 0;
	g_p4.qhead = g_p4.qtail = 0;
	g_p4.paused = false;
	g_p4.quitAsked = false;
	g_p4.wantsText = false;
	g_p4.rate = opts->rate;
	s_frames_made = 0;
	svm_rt_init();

	char cwd[192];
	dir_of(ini, cwd, sizeof cwd);
	s_sys = new OSystem_P4OS(cwd, ini);
	Common::StringMap &st = s_sys->_startSettings;
	// ScummVM's menus in the theme built into the code: no theme files
	st["gui_theme"] = "builtin";
	st["subtitles"] = opts->subtitles ? "true" : "false";
	st["speech_mute"] = opts->speech ? "false" : "true";
	put_setting(st, "music_volume", opts->music_volume);
	put_setting(st, "sfx_volume", opts->sfx_volume);
	put_setting(st, "speech_volume", opts->speech_volume);
	put_setting(st, "talkspeed", opts->talkspeed);
	if (opts->music[0])
		st["music_driver"] = opts->music;
	if (opts->lang[0])
		st["language"] = opts->lang;
	g_system = s_sys;

	s_state = SVM_ST_STARTING;
	s_thread_done = false;
	// ScummVM's engines recurse (SCI's virtual machine, the GUI's
	// dialogs): a generous stack, in PSRAM like every thread's here
	if (!aos_hal_thread_start("scummvm", engine_main, nullptr, 256 * 1024, 3)) {
		s_thread_done = true;
		s_state = SVM_ST_FAILED;
		snprintf(s_error, sizeof s_error, "no thread");
		g_system = nullptr;
		delete s_sys;
		s_sys = nullptr;
		return false;
	}
	return true;
}

static int m_state() {
	return s_state;
}

static const char *m_error() {
	return s_error;
}

static void m_post(const svm_event_t *ev) {
	p4_lock();
	int next = (g_p4.qhead + 1) % ARRAYSIZE(g_p4.q);
	if (next != g_p4.qtail) {
		g_p4.q[g_p4.qhead] = *ev;
		g_p4.qhead = next;
	}
	p4_unlock();
}

static uint32 s_taken_seq;

static bool m_frame_take(svm_frame_t *f) {
	bool got = false;
	p4_lock();
	int r = g_p4.fr.ready;
	if (r >= 0 && g_p4.fr.seq != s_taken_seq && g_p4.fr.shown < 0) {
		g_p4.fr.shown = r;
		g_p4.fr.ready = -1;
		s_taken_seq = g_p4.fr.seq;
		f->px = g_p4.fr.buf[r];
		f->w = g_p4.fr.w[r];
		f->h = g_p4.fr.h[r];
		f->stride = g_p4.fr.w[r];
		f->mx = g_p4.fr.mx[r];
		f->my = g_p4.fr.my[r];
		f->overlay = g_p4.fr.overlay[r];
		f->cursor = g_p4.fr.cursor[r];
		f->seq = g_p4.fr.seq;
		got = true;
	}
	p4_unlock();
	return got;
}

static void m_frame_release() {
	p4_lock();
	g_p4.fr.shown = -1;
	p4_unlock();
}

static void m_pause(bool on) {
	g_p4.paused = on;
}

static bool m_wants_text() {
	return g_p4.wantsText;
}

static void m_stats(char *out, int len) {
	OSystem_P4OS *sys = s_sys;
	unsigned dry = sys && sys->getMixerManager() ? ((P4Mixer *)sys->getMixerManager())->dry() : 0;
	snprintf(out, (size_t)len, "%u frames made, sound dry %u times", (unsigned)s_frames_made, dry);
	s_frames_made = 0;
}

static bool m_shutdown(int wait_ms) {
	if (!s_thread_done) {
		g_p4.quitAsked = true;
		g_p4.paused = false;
		svm_event_t q = {};
		q.type = SVM_EV_QUIT;
		m_post(&q);
		for (int t = 0; t < wait_ms && !s_thread_done; t += 10)
			aos_hal_sleep_ms(10);
		if (!s_thread_done) {
			p4_log("the game did not end in %d ms", wait_ms);
			return false;
		}
	}
	p4_lock();
	frames_free();
	p4_unlock();
	svm_rt_fini();
	s_state = SVM_ST_IDLE;
	return true;
}

static const svm_api_t API = {
	SVM_ABI, SVM_ENGINES,
	m_init, m_detect, m_start, m_state, m_error, m_post, m_frame_take, m_frame_release,
	m_pause, m_wants_text, m_stats, m_shutdown,
};

extern "C" __attribute__((visibility("default"))) const svm_api_t *svm_module_api(void) {
	return &API;
}
