/*
 * P4OS - ScummVM: MP3 with minimp3 (lieff, CC0, third/minimp3) in place
 * of ScummVM's libmad decoder (audio/decoders/mp3.cpp, not built).
 *
 * What the engines here need of it is a seekable stream over a file: the
 * voices of Flight of the Amazon Queen's talkie, a SCUMM game's
 * compressed speech (.so3), CD tracks as .mp3, a WAV that holds MP3.
 * minimp3 is integer out, float inside (the P4 has single-precision
 * floats), and needs no tables of its own; the firmware has a copy too, but
 * with a layout of its own player's, so this is the module's, under names
 * of its own (svm_mp3dec_*: in the simulator every app shares one program
 * with the firmware's). The decoder's scratch (16 KB) goes on the stack:
 * streams are read in the module's mixing thread (p4os_system.cpp), whose
 * stack is sized for it.
 *
 * Seeking decodes from the start up to the place without synthesizing
 * (minimp3 with no output buffer only walks the frames): the engines seek
 * rarely, and mostly to the start.
 */
#define FORBIDDEN_SYMBOL_ALLOW_ALL

#include "common/scummsys.h"

#ifdef USE_MAD

#include "audio/audiostream.h"
#include "audio/decoders/mp3.h"
#include "common/stream.h"
#include "common/util.h"

void p4_log(const char *fmt, ...);

#define mp3dec_init svm_mp3dec_init
#define mp3dec_decode_frame svm_mp3dec_decode_frame
#define MINIMP3_ONLY_MP3
#define MINIMP3_NO_SIMD
#define MINIMP3_IMPLEMENTATION
#include "minimp3/minimp3.h"

namespace Audio {

class P4MP3Stream : public SeekableAudioStream {
public:
	P4MP3Stream(Common::SeekableReadStream *in, DisposeAfterUse::Flag dispose)
		: _in(in), _dispose(dispose), _have(0), _used(0), _pcmN(0), _pcmPos(0),
		  _channels(0), _rate(0), _eos(false), _pos(0), _length(-1) {
		reset();
		// the first frame says the rate and the channels
		decode(true);
	}

	~P4MP3Stream() override {
		if (_dispose == DisposeAfterUse::YES)
			delete _in;
	}

	bool ok() const { return _channels > 0 && _rate > 0; }

	int readBuffer(int16 *buffer, const int numSamples) override {
		int done = 0;
		while (done < numSamples) {
			if (_pcmPos >= _pcmN * _channels) {
				if (!decode(true))
					break;
				continue;
			}
			int n = MIN(numSamples - done, _pcmN * _channels - _pcmPos);
			memcpy(buffer + done, _pcm + _pcmPos, n * 2);
			_pcmPos += n;
			done += n;
		}
		return done;
	}

	bool isStereo() const override { return _channels == 2; }
	int getRate() const override { return _rate; }
	bool endOfData() const override { return _eos && _pcmPos >= _pcmN * _channels; }

	bool seek(const Timestamp &where) override {
		uint32 target = (uint32)where.convertToFramerate(_rate).totalNumberOfFrames();
		reset();
		uint32 at = 0;
		// walk whole frames without making their sound
		while (true) {
			int got = walk();
			if (got <= 0)
				return target == 0;
			if (at + (uint32)got > target) {
				// this frame holds the place: make it and skip into it
				rewindFrame();
				if (!decode(true))
					return false;
				_pcmPos = (int)(target - at) * _channels;
				return true;
			}
			at += (uint32)got;
		}
	}

	Timestamp getLength() const override {
		if (_length < 0) {
			// counted once, on a decoder of its own over the same file
			P4MP3Stream *self = const_cast<P4MP3Stream *>(this);
			int64 keep = _in->pos();
			mp3dec_t d;
			mp3dec_init(&d);
			uint32 frames = 0;
			byte buf[16384];
			int have = 0;
			_in->seek(0);
			bool more = true;
			while (more || have > 0) {
				if (more && have < (int)sizeof(buf) / 2) {
					int r = _in->read(buf + have, sizeof(buf) - have);
					if (r <= 0)
						more = false;
					have += MAX(r, 0);
				}
				mp3dec_frame_info_t info;
				int n = mp3dec_decode_frame(&d, buf, have, nullptr, &info);
				if (!info.frame_bytes) {
					if (!more)
						break;
					continue;
				}
				frames += (uint32)n;
				memmove(buf, buf + info.frame_bytes, have - info.frame_bytes);
				have -= info.frame_bytes;
			}
			_in->seek(keep);
			self->_length = frames;
		}
		return Timestamp(0, (uint32)_length, _rate ? _rate : 22050);
	}

private:
	void reset() {
		mp3dec_init(&_dec);
		_in->seek(0);
		_have = _used = 0;
		_pcmN = _pcmPos = 0;
		_eos = false;
	}

	void fill() {
		if (_used > 0) {
			memmove(_buf, _buf + _used, _have - _used);
			_have -= _used;
			_used = 0;
		}
		if (_have < (int)sizeof(_buf) && !_in->eos()) {
			int r = _in->read(_buf + _have, sizeof(_buf) - _have);
			if (r > 0)
				_have += r;
		}
	}

	/* the next frame: its sound into _pcm when make; false at the end */
	bool decode(bool make) {
		for (int tries = 0; tries < 64; tries++) {
			if (_have - _used < 2048)
				fill();
			if (_have - _used <= 0) {
				_eos = true;
				return false;
			}
			mp3dec_frame_info_t info;
			_lastAt = _used;
			int n = mp3dec_decode_frame(&_dec, _buf + _used, _have - _used, make ? _pcm : nullptr, &info);
			_used += info.frame_bytes;
			if (!info.frame_bytes) {
				// nothing more in what is left
				if (_in->eos()) {
					_eos = true;
					return false;
				}
				_used = _have;
				continue;
			}
			if (n > 0) {
				if (!_channels) {
					_channels = info.channels;
					_rate = info.hz;
				}
				_pcmN = n;
				_pcmPos = 0;
				return true;
			}
		}
		_eos = true;
		return false;
	}

	int walk() {
		if (!decode(false))
			return -1;
		int n = _pcmN;
		_pcmN = _pcmPos = 0;
		return n;
	}

	void rewindFrame() {
		_used = _lastAt;
	}

	Common::SeekableReadStream *_in;
	DisposeAfterUse::Flag _dispose;
	mp3dec_t _dec;
	byte _buf[16384];
	int _have, _used, _lastAt;
	int16 _pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
	int _pcmN, _pcmPos;
	int _channels, _rate;
	bool _eos;
	int64 _pos;
	int64 _length;
};

SeekableAudioStream *makeMP3Stream(Common::SeekableReadStream *stream, DisposeAfterUse::Flag disposeAfterUse) {
	if (!stream)
		return nullptr;
	P4MP3Stream *s = new P4MP3Stream(stream, disposeAfterUse);
	if (!s->ok()) {
		delete s;
		return nullptr;
	}
	static int s_said;
	if (!s_said++)
		p4_log("mp3: %d Hz, %s", s->getRate(), s->isStereo() ? "stereo" : "mono");
	return s;
}

/* only the video decoders ask for these, and none of this port's engines
 * plays an MP3 video */
PacketizedAudioStream *makePacketizedMP3Stream(Common::SeekableReadStream &firstPacket) {
	return nullptr;
}

PacketizedAudioStream *makePacketizedMP3Stream(uint channels, uint rate) {
	return nullptr;
}

} // End of namespace Audio

#endif // USE_MAD
