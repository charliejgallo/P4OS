/*
 * P4OS - ScummVM: the backend's pieces and what they share with the app's
 * side of the module (p4os_module.cpp): the frames, the input queue, the
 * pause, the host's locks and log.
 */
#ifndef P4OS_PORT_H
#define P4OS_PORT_H

#include "common/scummsys.h"
#include "common/events.h"
#include "common/mutex.h"
#include "common/system.h"
#include "backends/graphics/graphics.h"
#include "backends/mixer/mixer.h"
#include "backends/modular-backend.h"
#include "graphics/surface.h"

#include "svm_api.h"

/* ---- shared with the app (p4os_module.cpp) ---- */

/* The frames: three buffers, so the engine never waits for the app and the
 * app never shows a half-made frame. One is being drawn, one is ready, one
 * is being shown. */
struct P4Frames {
	uint16 *buf[3];
	int w[3], h[3];
	int mx[3], my[3];
	bool overlay[3], cursor[3];
	size_t cap;             // pixels each buffer holds
	int ready;              // -1: none
	int shown;              // -1: none
	uint32 seq;
};

/* What the module's side and ScummVM's thread share; one per module. */
struct P4Shared {
	const svm_host_t *host;
	void *lock;             // frames, events, flags
	P4Frames fr;
	svm_event_t q[128];
	int qhead, qtail;
	volatile bool paused;
	volatile bool wantsText;
	volatile bool quitAsked;
	int rate;
};
extern P4Shared g_p4;

void p4_lock();
void p4_unlock();
void p4_log(const char *fmt, ...) GCC_PRINTF(1, 2);
bool p4_pop_event(svm_event_t *ev);
/* frames: the engine's side */
uint16 *p4_frame_begin(int w, int h, int *slot);
void p4_frame_end(int slot, int w, int h, int mx, int my, bool overlay, bool cursor);
/* sleeps while the app holds the game still; false once a quit is asked */
void p4_wait_unpaused();

/* ---- the graphics manager ---- */

class P4Graphics : public GraphicsManager {
public:
	P4Graphics();
	~P4Graphics() override;

	bool hasFeature(OSystem::Feature f) const override;
	void setFeatureState(OSystem::Feature f, bool enable) override;
	bool getFeatureState(OSystem::Feature f) const override;

	void initSize(uint width, uint height, const Graphics::PixelFormat *format) override;
	int getScreenChangeID() const override { return _changeId; }
	void beginGFXTransaction() override {}
	OSystem::TransactionError endGFXTransaction() override { return OSystem::kTransactionSuccess; }
	int16 getHeight() const override { return _screen.h; }
	int16 getWidth() const override { return _screen.w; }
	void setPalette(const byte *colors, uint start, uint num) override;
	void grabPalette(byte *colors, uint start, uint num) const override;
	void copyRectToScreen(const void *buf, int pitch, int x, int y, int w, int h) override;
	Graphics::Surface *lockScreen() override { return &_screen; }
	void unlockScreen() override {}
	void fillScreen(uint32 col) override;
	void fillScreen(const Common::Rect &r, uint32 col) override;
	void updateScreen() override;
	void setShakePos(int shakeXOffset, int shakeYOffset) override;
	void setFocusRectangle(const Common::Rect &rect) override {}
	void clearFocusRectangle() override {}

	void showOverlay(bool inGUI) override;
	void hideOverlay() override;
	bool isOverlayVisible() const override { return _overlayVisible; }
	Graphics::PixelFormat getOverlayFormat() const override;
	void clearOverlay() override;
	void grabOverlay(Graphics::Surface &surface) const override;
	void copyRectToOverlay(const void *buf, int pitch, int x, int y, int w, int h) override;
	int16 getOverlayHeight() const override { return _overlay.h; }
	int16 getOverlayWidth() const override { return _overlay.w; }

	bool showMouse(bool visible) override;
	void warpMouse(int x, int y) override;
	void setMouseCursor(const void *buf, uint w, uint h, int hotspotX, int hotspotY, uint32 keycolor,
	                    bool dontScale, const Graphics::PixelFormat *format, const byte *mask) override;
	void setCursorPalette(const byte *colors, uint start, uint num) override;

	/* the pointer, in the coordinates of what is on screen now */
	void mouseTo(int x, int y);
	void mouseBy(int dx, int dy);
	int mouseX() const { return _mx; }
	int mouseY() const { return _my; }

private:
	void sizeOverlay();
	void drawCursor(uint16 *dst, int dw, int dh);

	Graphics::Surface _screen;
	Graphics::Surface _overlay;
	uint16 _pal[256];
	byte _palRGB[768];
	uint16 _cpal[256];
	bool _cpalOn;
	bool _overlayVisible;
	int _changeId;
	int _shakeX, _shakeY;
	// the cursor
	byte *_cur;
	byte *_curMask;
	int _cw, _ch, _chx, _chy, _cbpp;
	uint32 _ckey;
	bool _cursorVisible;
	int _mx, _my;
};

/* ---- the mixer ----
 * ScummVM's mixer runs in a thread of the module's own, with a stack for
 * what it calls (the OPL synthesizers, Vorbis and MP3 decoders), into a
 * ring; the system's sound thread (aos_hal_snd_open, 4 KB of stack) only
 * copies out of it. */

class P4Mixer : public MixerManager {
public:
	explicit P4Mixer(int rate) : _rate(rate), _open(false), _run(false), _done(true), _head(0), _tail(0), _dry(0) {}
	~P4Mixer() override;
	void init() override;
	void suspendAudio() override { _audioSuspended = true; }
	int resumeAudio() override;
	void close();
	uint32 dry() const { return _dry; }

private:
	static void fill(int16_t *out, int n, void *arg);
	static void mixMain(void *arg);

	enum { RING = 8192, AHEAD = 3072, CHUNK = 512 };
	int _rate;
	bool _open;
	volatile bool _run, _done;
	int16 _ring[RING];
	volatile uint32 _head, _tail;   // written by the mixing thread, read by the sound thread
	volatile uint32 _dry;
};

/* ---- the system ---- */

class OSystem_P4OS : public ModularMixerBackend, public ModularGraphicsBackend, Common::EventSource {
public:
	OSystem_P4OS(const Common::String &cwd, const Common::String &ini);
	~OSystem_P4OS() override;

	void initBackend() override;
	bool pollEvent(Common::Event &event) override;
	Common::MutexInternal *createMutex() override;
	uint32 getMillis(bool skipRecord = false) override;
	void delayMillis(uint msecs) override;
	void getTimeAndDate(TimeDate &td, bool skipRecord = false) const override;
	void quit() override;
	void fatalError() override;
	void logMessage(LogMessageType::Type type, const char *message) override;
	void addSysArchivesToSearchSet(Common::SearchSet &s, int priority) override;
	Common::Path getDefaultConfigFileName() override;
	void registerDefaultSettings(const Common::String &target) const override;
	void updateStartSettings(const Common::String &executable, Common::String &command,
	                         Common::StringMap &startSettings, Common::StringArray &additionalArgs) override;
	bool hasFeature(Feature f) override;
	void setFeatureState(Feature f, bool enable) override;
	bool getFeatureState(Feature f) override;
	Common::String getSystemLanguage() const override;

	/* the settings the app asked for, added to the command line's */
	Common::StringMap _startSettings;
	/* stops the timers' thread and waits for it */
	void stopTimers();

private:
	static void timerMain(void *arg);

	Common::String _cwd, _ini;
	uint64 _start;
	volatile bool _timerRun, _timerDone;
};

#endif
