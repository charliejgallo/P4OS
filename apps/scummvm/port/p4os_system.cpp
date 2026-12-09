/*
 * P4OS - ScummVM: the system (OSystem) over the firmware's HAL.
 *
 * Time from aos_hal_uptime_ms(), locks lent by the app (the firmware cannot
 * free one: the app keeps a pool), the sound pulled by the system's sound
 * thread (aos_hal_snd_open: mono, 16 bits) straight out of ScummVM's mixer,
 * the timers in a thread of their own every 10 ms as the SDL backend does,
 * and the input from the queue the app fills (p4os_module.cpp).
 */
#define FORBIDDEN_SYMBOL_ALLOW_ALL

#include "p4os_port.h"
#include "p4os_fs.h"

#include "audio/mixer_intern.h"
#include "backends/events/default/default-events.h"
#include "backends/saves/default/default-saves.h"
#include "backends/timer/default/default-timer.h"
#include "common/config-manager.h"
#include "common/fs.h"
#include "common/translation.h"

#include "aos_hal.h"

#include <setjmp.h>
#include <string.h>
#include <time.h>

extern jmp_buf g_p4_exit;       // p4os_module.cpp
extern volatile int g_p4_exit_code;

/* ---- locks ---- */

class P4Mutex : public Common::MutexInternal {
public:
	P4Mutex() : _m(g_p4.host->mutex_get()) {}
	~P4Mutex() override { g_p4.host->mutex_put(_m); }
	bool lock() override { if (_m) aos_hal_mutex_lock(_m); return true; }
	bool unlock() override { if (_m) aos_hal_mutex_unlock(_m); return true; }

private:
	void *_m;
};

/* ---- the mixer ---- */

void P4Mixer::init() {
	// mono: the board has one speaker, and the system's stream is mono
	_mixer = new Audio::MixerImpl(_rate, false, CHUNK);
	_mixer->setReady(true);
	_run = true;
	_done = false;
	if (!aos_hal_thread_start("svm_mix", mixMain, this, 64 * 1024, 5)) {
		_run = false;
		_done = true;
		p4_log("no mixing thread");
		return;
	}
	_open = aos_hal_snd_open((uint32_t)_rate, 50, fill, this);
	if (!_open)
		p4_log("no sound stream at %d Hz", _rate);
}

void P4Mixer::mixMain(void *arg) {
	P4Mixer *m = (P4Mixer *)arg;
	int16 chunk[CHUNK];
	while (m->_run) {
		uint32 queued = m->_head - m->_tail;
		if (m->_audioSuspended || g_p4.paused || queued + CHUNK > AHEAD) {
			aos_hal_sleep_ms(4);
			continue;
		}
		m->_mixer->mixCallback((byte *)chunk, CHUNK * 2);
		uint32 h = m->_head;
		for (int i = 0; i < CHUNK; i++)
			m->_ring[(h + i) % RING] = chunk[i];
		__sync_synchronize();
		m->_head = h + CHUNK;
	}
	m->_done = true;
}

void P4Mixer::fill(int16_t *out, int n, void *arg) {
	P4Mixer *m = (P4Mixer *)arg;
	uint32 t = m->_tail;
	uint32 have = m->_head - t;
	int k = (int)MIN<uint32>(have, (uint32)n);
	for (int i = 0; i < k; i++)
		out[i] = m->_ring[(t + i) % RING];
	if (k < n) {
		memset(out + k, 0, (size_t)(n - k) * 2);
		if (!g_p4.paused && !m->_audioSuspended)
			m->_dry++;
	}
	__sync_synchronize();
	m->_tail = t + (uint32)k;
}

int P4Mixer::resumeAudio() {
	if (!_audioSuspended)
		return -2;
	_audioSuspended = false;
	return 0;
}

void P4Mixer::close() {
	// the system's thread first, then the mixing one: neither may run on
	// into the module once it is gone
	if (_open) {
		aos_hal_snd_close();
		_open = false;
	}
	if (!_done) {
		_run = false;
		for (int i = 0; i < 400 && !_done; i++)
			aos_hal_sleep_ms(5);
	}
}

P4Mixer::~P4Mixer() {
	close();
}

/* ---- the system ---- */

OSystem_P4OS::OSystem_P4OS(const Common::String &cwd, const Common::String &ini)
	: _cwd(cwd), _ini(ini), _start(aos_hal_uptime_ms()), _timerRun(false), _timerDone(true) {
	_fsFactory = new P4FSFactory(cwd);
}

OSystem_P4OS::~OSystem_P4OS() {
	stopTimers();
	// the sound thread must stop calling the mixer before it goes
	if (_mixerManager)
		((P4Mixer *)_mixerManager)->close();
}

void OSystem_P4OS::timerMain(void *arg) {
	OSystem_P4OS *s = (OSystem_P4OS *)arg;
	while (s->_timerRun) {
		if (!g_p4.paused && s->_timerManager)
			((DefaultTimerManager *)s->_timerManager)->checkTimers(10);
		aos_hal_sleep_ms(10);
	}
	s->_timerDone = true;
}

void OSystem_P4OS::stopTimers() {
	if (_timerDone)
		return;
	_timerRun = false;
	for (int i = 0; i < 200 && !_timerDone; i++)
		aos_hal_sleep_ms(5);
}

void OSystem_P4OS::initBackend() {
	_timerManager = new DefaultTimerManager();
	_eventManager = new DefaultEventManager(this);
	_savefileManager = new DefaultSaveFileManager();
	_graphicsManager = new P4Graphics();
	_mixerManager = new P4Mixer(g_p4.rate > 0 ? g_p4.rate : 22050);
	_mixerManager->init();
	_timerRun = true;
	_timerDone = false;
	if (!aos_hal_thread_start("svm_timer", timerMain, this, 16384, 4)) {
		_timerRun = false;
		_timerDone = true;
		p4_log("no timer thread");
	}
	BaseBackend::initBackend();
}

bool OSystem_P4OS::pollEvent(Common::Event &event) {
	p4_wait_unpaused();
	svm_event_t e;
	while (p4_pop_event(&e)) {
		P4Graphics *g = (P4Graphics *)_graphicsManager;
		event = Common::Event();
		switch (e.type) {
		case SVM_EV_MOVE:
		case SVM_EV_MOVE_REL: {
			int ox = g->mouseX(), oy = g->mouseY();
			if (e.type == SVM_EV_MOVE)
				g->mouseTo(e.x, e.y);
			else
				g->mouseBy(e.x, e.y);
			if (g->mouseX() == ox && g->mouseY() == oy)
				continue;
			event.type = Common::EVENT_MOUSEMOVE;
			event.relMouse = Common::Point(g->mouseX() - ox, g->mouseY() - oy);
			break;
		}
		case SVM_EV_LDOWN: event.type = Common::EVENT_LBUTTONDOWN; break;
		case SVM_EV_LUP:   event.type = Common::EVENT_LBUTTONUP; break;
		case SVM_EV_RDOWN: event.type = Common::EVENT_RBUTTONDOWN; break;
		case SVM_EV_RUP:   event.type = Common::EVENT_RBUTTONUP; break;
		case SVM_EV_MDOWN: event.type = Common::EVENT_MBUTTONDOWN; break;
		case SVM_EV_MUP:   event.type = Common::EVENT_MBUTTONUP; break;
		case SVM_EV_WHEEL:
			if (!e.y)
				continue;
			event.type = e.y > 0 ? Common::EVENT_WHEELUP : Common::EVENT_WHEELDOWN;
			break;
		case SVM_EV_KEYDOWN:
		case SVM_EV_KEYUP: {
			event.type = e.type == SVM_EV_KEYDOWN ? Common::EVENT_KEYDOWN : Common::EVENT_KEYUP;
			byte f = 0;
			if (e.mods & SVM_MOD_SHIFT) f |= Common::KBD_SHIFT;
			if (e.mods & SVM_MOD_CTRL)  f |= Common::KBD_CTRL;
			if (e.mods & SVM_MOD_ALT)   f |= Common::KBD_ALT;
			event.kbd = Common::KeyState((Common::KeyCode)e.key, e.ascii, f);
			break;
		}
		case SVM_EV_MENU: event.type = Common::EVENT_MAINMENU; break;
		case SVM_EV_QUIT: event.type = Common::EVENT_QUIT; break;
		default:
			continue;
		}
		event.mouse = Common::Point(g->mouseX(), g->mouseY());
		return true;
	}
	return false;
}

Common::MutexInternal *OSystem_P4OS::createMutex() {
	return new P4Mutex();
}

uint32 OSystem_P4OS::getMillis(bool skipRecord) {
	return (uint32)(aos_hal_uptime_ms() - _start);
}

void OSystem_P4OS::delayMillis(uint msecs) {
	aos_hal_sleep_ms(msecs ? msecs : 1);
}

void OSystem_P4OS::getTimeAndDate(TimeDate &td, bool skipRecord) const {
	time_t now = time(nullptr);
	struct tm t;
	localtime_r(&now, &t);
	td.tm_sec = t.tm_sec;
	td.tm_min = t.tm_min;
	td.tm_hour = t.tm_hour;
	td.tm_mday = t.tm_mday;
	td.tm_mon = t.tm_mon;
	td.tm_year = t.tm_year;
	td.tm_wday = t.tm_wday;
}

void OSystem_P4OS::quit() {
	g_p4_exit_code = 0;
	longjmp(g_p4_exit, 1);
}

void OSystem_P4OS::fatalError() {
	g_p4_exit_code = 1;
	longjmp(g_p4_exit, 1);
}

void OSystem_P4OS::logMessage(LogMessageType::Type type, const char *message) {
	if (type == LogMessageType::kDebug)
		return;
	p4_log("%s", message);
}

void OSystem_P4OS::addSysArchivesToSearchSet(Common::SearchSet &s, int priority) {
	// the engines' data files (sky.cpt, queen.tbl, lure.dat, drascula.dat)
	// next to the games' folders, for games the person brought
	s.add("p4os_data", new Common::FSDirectory(Common::Path(_cwd, '/'), 1), priority);
}

Common::Path OSystem_P4OS::getDefaultConfigFileName() {
	return Common::Path(_ini, '/');
}

void OSystem_P4OS::registerDefaultSettings(const Common::String &target) const {
	ConfMan.registerDefault("gui_theme", "builtin");
	ConfMan.registerDefault("confirm_exit", false);
	ConfMan.registerDefault("opl_driver", "mame");
	ConfMan.registerDefault("music_driver", "adlib");
	ConfMan.registerDefault("gui_return_to_launcher_at_exit", false);
	ConfMan.registerDefault("autosave_period", 0);
	Common::String saves = _ini;
	const char *sl = strrchr(_ini.c_str(), '/');
	if (sl)
		saves = Common::String(_ini.c_str(), sl);
	saves += "/partidas";
	ConfMan.registerDefault("savepath", saves);
}

void OSystem_P4OS::updateStartSettings(const Common::String &executable, Common::String &command,
                                       Common::StringMap &startSettings, Common::StringArray &additionalArgs) {
	for (Common::StringMap::const_iterator i = _startSettings.begin(); i != _startSettings.end(); ++i)
		startSettings[i->_key] = i->_value;
}

bool OSystem_P4OS::hasFeature(Feature f) {
	if (f == kFeatureVirtualKeyboard || f == kFeatureNoQuit)
		return f == kFeatureVirtualKeyboard;
	return ModularGraphicsBackend::hasFeature(f);
}

void OSystem_P4OS::setFeatureState(Feature f, bool enable) {
	if (f == kFeatureVirtualKeyboard) {
		g_p4.wantsText = enable;
		return;
	}
	ModularGraphicsBackend::setFeatureState(f, enable);
}

bool OSystem_P4OS::getFeatureState(Feature f) {
	if (f == kFeatureVirtualKeyboard)
		return g_p4.wantsText;
	return ModularGraphicsBackend::getFeatureState(f);
}

Common::String OSystem_P4OS::getSystemLanguage() const {
	return "es_ES";
}
