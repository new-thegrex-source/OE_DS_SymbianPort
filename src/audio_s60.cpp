/* S60 3rd Edition MMF sink. The WAVs and the stream are both signed 16-bit
 * mono at 8 kHz. The game tick and all MMF callbacks share one active
 * scheduler, so channel changes never race mixing or PCM cache shutdown. */
#include <e32base.h>
#include <mdaaudiooutputstream.h>
#include <mda/common/audio.h>
extern "C" {
#include "platform.h"
#include "pmd.h"
void Oe_warn(const char* fmt, ...);
}

struct Channel {
	const int16_t* pcm;
	int samples;
	int pos;    // sample index, including tracks longer than 65535 samples
	int loops;  // remaining extra plays, -1 forever
	int volume;
};

static Channel gChannels[AUDIO_CHANNELS];

static bool HasAudio()
{
	for (int c = 0; c < AUDIO_CHANNELS; ++c)
		if (gChannels[c].pcm)
			return true;
	return false;
}

static int Mix(int16_t* out, int capacity)
{
	int n = 0;
	while (n < capacity) {
		int acc = 0;
		bool playing = false;
		for (int c = 0; c < AUDIO_CHANNELS; ++c) {
			Channel& ch = gChannels[c];
			if (!ch.pcm)
				continue;
			playing = true;
			acc += ch.pcm[ch.pos++] * ch.volume;
			if (ch.pos == ch.samples) {
				if (!ch.loops)
					ch.pcm = 0;
				else if (ch.loops > 0)
					--ch.loops;
				ch.pos = 0;
			}
		}
		if (!playing)
			break;
		acc /= 100;
		out[n++] = (int16_t)(acc > 32767 ? 32767 : acc < -32768 ? -32768 : acc);
	}
	return n;
}

/* WriteL retains its descriptor until MaoscBufferCopied. Double-buffer 32 ms
 * per descriptor, then let MMF drain and release the device while idle.
 * Defer opening/reopening to the scheduler, outside game drawing and MMF
 * callbacks. A temporarily busy audio device should not stop the game. */
class COeAudio : public CTimer, public MMdaAudioOutputStreamCallback {
public:
	static COeAudio* NewL()
	{
		COeAudio* self = new (ELeave) COeAudio;
		CleanupStack::PushL(self);
		self->ConstructL();
		CActiveScheduler::Add(self);
		CleanupStack::Pop(self);
		return self;
	}

	~COeAudio()
	{
		Cancel();
		Close();
	}

	void Kick()
	{
		if (!iPaused && !IsActive() && !iOpening && HasAudio())
			After(0);
	}

	void Pause(TBool pause)
	{
		iPaused = pause;
		if (pause) {
			Cancel();
			Close();
		} else {
			Kick();
		}
	}

private:
	COeAudio() : CTimer(CActive::EPriorityStandard) {}

	void Close()
	{
		CMdaAudioOutputStream* stream = iStream;
		iStream = 0; // ignore any callbacks during Stop()
		if (stream && !iOpening)
			stream->Stop();
		delete stream;
		iOpening = iFailed = EFalse;
		iQueued[0] = iQueued[1] = EFalse;
	}

	void Fail(TInt error)
	{
		if (iFailed)
			return;
		iFailed = ETrue;
		iOpening = EFalse;
		if (error != iLastError) {
			Oe_warn("MMF audio error %d", (int)error);
			iLastError = error;
		}
		// Expire stale effects. Continue looping music after a phone call.
		for (int c = 0; c < AUDIO_CHANNELS; ++c)
			if (gChannels[c].loops >= 0)
				gChannels[c].pcm = 0;
		Cancel();
		After(500000);
	}

	void RunL()
	{
		if (iFailed)
			Close();
		if (iPaused || !HasAudio())
			return;
		if (!iStream) {
			TRAPD(err, iStream = CMdaAudioOutputStream::NewL(*this));
			if (err != KErrNone) {
				Fail(err);
				return;
			}
			iOpening = ETrue;
			iStream->Open(0);
		} else {
			Fill();
		}
	}

	void Fill()
	{
		if (!iStream || iOpening || iFailed || iPaused)
			return;
		for (int i = 0; i < 2; ++i) {
			if (iQueued[i])
				continue;
			int n = Mix(iPcm[i], KFrames);
			if (!n)
				break;
			iBuffer[i].Set((const TUint8*)iPcm[i], n * sizeof(int16_t));
			iQueued[i] = ETrue;
			TRAPD(err, iStream->WriteL(iBuffer[i]));
			if (err != KErrNone) {
				Fail(err);
				return;
			}
		}
	}

	void MaoscOpenComplete(TInt error)
	{
		if (!iStream || iFailed)
			return;
		iOpening = EFalse;
		if (error != KErrNone) {
			Fail(error);
			return;
		}
		TRAPD(err, iStream->SetAudioPropertiesL(TMdaAudioDataSettings::ESampleRate8000Hz,
		                                        TMdaAudioDataSettings::EChannelsMono));
		if (err != KErrNone) {
			Fail(err);
			return;
		}
		// The game already applies global and per-effect volume in Mix().
		iStream->SetVolume(iStream->MaxVolume());
		Fill();
	}

	void MaoscBufferCopied(TInt error, const TDesC8& buffer)
	{
		if (!iStream || iFailed)
			return;
		if (error != KErrNone) {
			Fail(error);
			return;
		}
		for (int i = 0; i < 2; ++i)
			if (iQueued[i] && buffer.Ptr() == iBuffer[i].Ptr())
				iQueued[i] = EFalse;
		Fill();
	}

	void MaoscPlayComplete(TInt error)
	{
		if (!iStream || iFailed)
			return;
		if (error != KErrNone && error != KErrUnderflow) {
			Fail(error);
			return;
		}
		// A drained MMF stream can accept new buffers on the next play.
		Kick();
	}

	enum { KFrames = 256 };
	CMdaAudioOutputStream* iStream;
	TBool iPaused, iOpening, iFailed;
	TInt iLastError;
	int16_t iPcm[2][KFrames];
	TPtrC8 iBuffer[2];
	TBool iQueued[2];
};

static COeAudio* gAudio;

extern "C" int Audio_init(void)
{
	Audio_shutdown();
	for (int c = 0; c < AUDIO_CHANNELS; ++c)
		gChannels[c].volume = 100;
	TRAPD(err, gAudio = COeAudio::NewL());
	if (err != KErrNone)
		Oe_warn("MMF initialization failed (%d)", (int)err);
	return err;
}

extern "C" void Audio_shutdown(void)
{
	delete gAudio;
	gAudio = 0;
	for (int c = 0; c < AUDIO_CHANNELS; ++c)
		gChannels[c].pcm = 0;
}

extern "C" void Audio_play(int channel, const int16_t* pcm, int samples, int rate, int loops)
{
	if (!gAudio || channel < 0 || channel >= AUDIO_CHANNELS || !pcm || samples <= 0 ||
	    rate != PMD_SAMPLE_RATE)
		return;
	Channel& ch = gChannels[channel];
	ch.pcm = pcm;
	ch.samples = samples;
	ch.pos = 0;
	ch.loops = loops;
	gAudio->Kick();
}

extern "C" void Audio_stop(int channel)
{
	if (channel >= 0 && channel < AUDIO_CHANNELS)
		gChannels[channel].pcm = 0;
}

extern "C" int Audio_isPlaying(int channel)
{
	return channel >= 0 && channel < AUDIO_CHANNELS && gChannels[channel].pcm != 0;
}

extern "C" void Audio_setVolume(int channel, int volume)
{
	if (channel >= 0 && channel < AUDIO_CHANNELS)
		gChannels[channel].volume = volume > 100 ? 100 : volume < 0 ? 0 : volume;
}

extern "C" void Audio_pauseAll(int pause)
{
	if (gAudio)
		gAudio->Pause(pause);
}
