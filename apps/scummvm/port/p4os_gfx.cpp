/*
 * P4OS - ScummVM: the screen.
 *
 * The games draw 8-bit pictures with a palette (320x200 almost always) and
 * ScummVM's own menus draw into a 16-bit overlay. Every updateScreen() puts
 * whichever is up through the palette into one of the three RGB565 frames
 * of p4os_module.cpp, with the cursor on top, and hands it to the app,
 * which scales it to the screen with the PPA. Nothing here touches the
 * panel or LVGL: this runs in ScummVM's thread.
 *
 * The overlay is the size of the game's screen, and never smaller than
 * 320x200, ScummVM's smallest menu layout; the pointer is kept in the
 * coordinates of whatever is shown, and converted when the overlay comes or
 * goes.
 */
#include "p4os_port.h"

#include "common/rect.h"
#include "graphics/pixelformat.h"

#include <string.h>

static const Graphics::PixelFormat kOverlayFormat(2, 5, 6, 5, 0, 11, 5, 0, 0);

static inline uint16 rgb565(byte r, byte g, byte b) {
	return (uint16)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

P4Graphics::P4Graphics()
	: _cpalOn(false), _overlayVisible(false), _changeId(0), _shakeX(0), _shakeY(0),
	  _cur(nullptr), _curMask(nullptr), _cw(0), _ch(0), _chx(0), _chy(0), _cbpp(1), _ckey(0),
	  _cursorVisible(false), _mx(0), _my(0) {
	memset(_pal, 0, sizeof _pal);
	memset(_palRGB, 0, sizeof _palRGB);
	memset(_cpal, 0, sizeof _cpal);
	initSize(320, 200, nullptr);
}

P4Graphics::~P4Graphics() {
	_screen.free();
	_overlay.free();
	free(_cur);
	free(_curMask);
}

bool P4Graphics::hasFeature(OSystem::Feature f) const {
	return f == OSystem::kFeatureCursorPalette;
}

void P4Graphics::setFeatureState(OSystem::Feature f, bool enable) {
	if (f == OSystem::kFeatureCursorPalette)
		_cpalOn = enable;
}

bool P4Graphics::getFeatureState(OSystem::Feature f) const {
	return f == OSystem::kFeatureCursorPalette && _cpalOn;
}

void P4Graphics::initSize(uint width, uint height, const Graphics::PixelFormat *format) {
	if (_screen.getPixels() && _screen.w == (int16)width && _screen.h == (int16)height)
		return;
	_screen.free();
	_screen.create(width, height, Graphics::PixelFormat::createFormatCLUT8());
	memset(_screen.getPixels(), 0, (size_t)width * height);
	sizeOverlay();
	_changeId++;
	p4_log("screen %ux%u", width, height);
}

void P4Graphics::sizeOverlay() {
	int w = MAX<int>(_screen.w, 320), h = MAX<int>(_screen.h, 200);
	if (_overlay.getPixels() && _overlay.w == w && _overlay.h == h)
		return;
	_overlay.free();
	_overlay.create(w, h, kOverlayFormat);
	memset(_overlay.getPixels(), 0, (size_t)w * h * 2);
}

void P4Graphics::setPalette(const byte *colors, uint start, uint num) {
	for (uint i = 0; i < num && start + i < 256; i++) {
		const byte *c = colors + i * 3;
		memcpy(_palRGB + (start + i) * 3, c, 3);
		_pal[start + i] = rgb565(c[0], c[1], c[2]);
	}
}

void P4Graphics::grabPalette(byte *colors, uint start, uint num) const {
	for (uint i = 0; i < num && start + i < 256; i++)
		memcpy(colors + i * 3, _palRGB + (start + i) * 3, 3);
}

void P4Graphics::setCursorPalette(const byte *colors, uint start, uint num) {
	for (uint i = 0; i < num && start + i < 256; i++) {
		const byte *c = colors + i * 3;
		_cpal[start + i] = rgb565(c[0], c[1], c[2]);
	}
	_cpalOn = true;
}

void P4Graphics::copyRectToScreen(const void *buf, int pitch, int x, int y, int w, int h) {
	const byte *src = (const byte *)buf;
	// clip, as the SDL backend asserts it but some engines go past
	if (x < 0) { src -= x; w += x; x = 0; }
	if (y < 0) { src -= y * pitch; h += y; y = 0; }
	if (x + w > _screen.w) w = _screen.w - x;
	if (y + h > _screen.h) h = _screen.h - y;
	if (w <= 0 || h <= 0)
		return;
	for (int r = 0; r < h; r++)
		memcpy((byte *)_screen.getBasePtr(x, y + r), src + r * pitch, w);
}

void P4Graphics::fillScreen(uint32 col) {
	memset(_screen.getPixels(), (int)col, (size_t)_screen.pitch * _screen.h);
}

void P4Graphics::fillScreen(const Common::Rect &r, uint32 col) {
	Common::Rect c = r;
	c.clip(Common::Rect(_screen.w, _screen.h));
	for (int y = c.top; y < c.bottom; y++)
		memset(_screen.getBasePtr(c.left, y), (int)col, c.width());
}

void P4Graphics::setShakePos(int shakeXOffset, int shakeYOffset) {
	_shakeX = shakeXOffset;
	_shakeY = shakeYOffset;
}

void P4Graphics::showOverlay(bool inGUI) {
	if (_overlayVisible)
		return;
	// the pointer goes from the game's coordinates to the overlay's
	_mx = _mx * _overlay.w / MAX<int>(_screen.w, 1);
	_my = _my * _overlay.h / MAX<int>(_screen.h, 1);
	_overlayVisible = true;
}

void P4Graphics::hideOverlay() {
	if (!_overlayVisible)
		return;
	_mx = _mx * _screen.w / MAX<int>(_overlay.w, 1);
	_my = _my * _screen.h / MAX<int>(_overlay.h, 1);
	_overlayVisible = false;
}

Graphics::PixelFormat P4Graphics::getOverlayFormat() const {
	return kOverlayFormat;
}

void P4Graphics::clearOverlay() {
	memset(_overlay.getPixels(), 0, (size_t)_overlay.pitch * _overlay.h);
}

void P4Graphics::grabOverlay(Graphics::Surface &surface) const {
	if (surface.w != _overlay.w || surface.h != _overlay.h || surface.format.bytesPerPixel != 2)
		return;
	for (int y = 0; y < _overlay.h; y++)
		memcpy(surface.getBasePtr(0, y), _overlay.getBasePtr(0, y), (size_t)_overlay.w * 2);
}

void P4Graphics::copyRectToOverlay(const void *buf, int pitch, int x, int y, int w, int h) {
	const byte *src = (const byte *)buf;
	if (x < 0) { src -= x * 2; w += x; x = 0; }
	if (y < 0) { src -= y * pitch; h += y; y = 0; }
	if (x + w > _overlay.w) w = _overlay.w - x;
	if (y + h > _overlay.h) h = _overlay.h - y;
	if (w <= 0 || h <= 0)
		return;
	for (int r = 0; r < h; r++)
		memcpy(_overlay.getBasePtr(x, y + r), src + r * pitch, (size_t)w * 2);
}

bool P4Graphics::showMouse(bool visible) {
	bool was = _cursorVisible;
	_cursorVisible = visible;
	return was;
}

void P4Graphics::mouseTo(int x, int y) {
	int w = _overlayVisible ? _overlay.w : _screen.w;
	int h = _overlayVisible ? _overlay.h : _screen.h;
	_mx = CLIP(x, 0, w - 1);
	_my = CLIP(y, 0, h - 1);
}

void P4Graphics::mouseBy(int dx, int dy) {
	mouseTo(_mx + dx, _my + dy);
}

void P4Graphics::warpMouse(int x, int y) {
	mouseTo(x, y);
}

void P4Graphics::setMouseCursor(const void *buf, uint w, uint h, int hotspotX, int hotspotY, uint32 keycolor,
                                bool dontScale, const Graphics::PixelFormat *format, const byte *mask) {
	int bpp = format ? format->bytesPerPixel : 1;
	if (bpp != 1 && bpp != 2)
		bpp = 1;
	free(_cur);
	free(_curMask);
	_cur = nullptr;
	_curMask = nullptr;
	_cw = _ch = 0;
	if (!buf || !w || !h)
		return;
	_cur = (byte *)malloc((size_t)w * h * bpp);
	if (!_cur)
		return;
	memcpy(_cur, buf, (size_t)w * h * bpp);
	if (mask) {
		_curMask = (byte *)malloc((size_t)w * h);
		if (_curMask)
			memcpy(_curMask, mask, (size_t)w * h);
	}
	_cw = w;
	_ch = h;
	_chx = hotspotX;
	_chy = hotspotY;
	_ckey = keycolor;
	_cbpp = bpp;
}

void P4Graphics::drawCursor(uint16 *dst, int dw, int dh) {
	if (!_cursorVisible || !_cur || !_cw)
		return;
	const uint16 *pal = _cpalOn ? _cpal : _pal;
	int x0 = _mx - _chx, y0 = _my - _chy;
	for (int y = 0; y < _ch; y++) {
		int sy = y0 + y;
		if (sy < 0 || sy >= dh)
			continue;
		uint16 *row = dst + (size_t)sy * dw;
		for (int x = 0; x < _cw; x++) {
			int sx = x0 + x;
			if (sx < 0 || sx >= dw)
				continue;
			int i = y * _cw + x;
			if (_curMask) {
				if (_curMask[i] == kCursorMaskTransparent)
					continue;
				if (_curMask[i] == kCursorMaskInvert) {
					row[sx] ^= 0xFFFF;
					continue;
				}
			}
			if (_cbpp == 1) {
				byte c = _cur[i];
				if (!_curMask && c == (byte)_ckey)
					continue;
				row[sx] = pal[c];
			} else {
				uint16 c = ((const uint16 *)_cur)[i];
				if (!_curMask && c == (uint16)_ckey)
					continue;
				row[sx] = c;
			}
		}
	}
}

void P4Graphics::updateScreen() {
	p4_wait_unpaused();
	int w = _overlayVisible ? _overlay.w : _screen.w;
	int h = _overlayVisible ? _overlay.h : _screen.h;
	int slot;
	uint16 *dst = p4_frame_begin(w, h, &slot);
	if (!dst)
		return;
	if (_overlayVisible) {
		for (int y = 0; y < h; y++)
			memcpy(dst + (size_t)y * w, _overlay.getBasePtr(0, y), (size_t)w * 2);
	} else {
		// the shake moves the picture; what it uncovers is black
		for (int y = 0; y < h; y++) {
			uint16 *d = dst + (size_t)y * w;
			int sy = y - _shakeY;
			if (sy < 0 || sy >= _screen.h) {
				memset(d, 0, (size_t)w * 2);
				continue;
			}
			const byte *s = (const byte *)_screen.getBasePtr(0, sy);
			if (_shakeX == 0) {
				for (int x = 0; x < w; x++)
					d[x] = _pal[s[x]];
			} else {
				for (int x = 0; x < w; x++) {
					int sx = x - _shakeX;
					d[x] = (sx < 0 || sx >= _screen.w) ? 0 : _pal[s[sx]];
				}
			}
		}
	}
	drawCursor(dst, w, h);
	p4_frame_end(slot, w, h, _mx, _my, _overlayVisible, _cursorVisible);
}
