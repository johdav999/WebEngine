'use strict';
(() => {
  const width = 1280, height = 720, fps = 30;
  const maxDurationMs = 120000, maxBytes = 128 * 1024 * 1024;
  const finalizeReserve = 4 * 1024 * 1024;
  const mimeTypes = {
    audio: ['video/webm;codecs=vp8,opus', 'video/mp4;codecs=avc1.42001f,mp4a.40.2', 'video/webm', 'video/mp4'],
    silent: ['video/webm;codecs=vp8', 'video/mp4;codecs=avc1.42001f', 'video/webm', 'video/mp4'],
  };

  class Recorder {
    #source;
    #createAudioMix;
    #onChange;
    #phase = 'idle';
    #message = '';
    #session = null;
    #clip = null;

    constructor(canvas, {createAudioMix, onChange = () => {}} = {}) {
      this.#source = canvas;
      this.#createAudioMix = createAudioMix;
      this.#onChange = onChange;
    }

    #mimeType() {
      const types = mimeTypes[this.#createAudioMix ? 'audio' : 'silent'];
      return types.find(type => window.MediaRecorder?.isTypeSupported?.(type));
    }

    get supported() { return !!this.#source.captureStream && !!this.#mimeType(); }
    get clip() { return this.#clip; }

    snapshot() {
      return {
        phase: this.#phase,
        message: this.#message,
        frames: this.#session?.frames ?? this.#clip?.frames ?? 0,
        bytes: this.#session?.bytes ?? this.#clip?.blob.size ?? 0,
        mimeType: this.#clip?.blob.type ?? '',
        hasClip: this.#clip !== null,
      };
    }

    #publish(phase, message = '') {
      this.#phase = phase;
      this.#message = message;
      this.#onChange(this.snapshot());
    }

    start() {
      if (this.#session || this.#phase === 'disposed') return false;
      let video, mix, recorder;
      try {
        const mimeType = this.#mimeType();
        if (!mimeType || !this.#source.captureStream) throw new Error('This browser has no supported clip encoder.');
        const canvas = document.createElement('canvas');
        canvas.width = width;
        canvas.height = height;
        const context = canvas.getContext('2d', {alpha: false});
        if (!context) throw new Error('Could not create the video capture canvas.');
        video = canvas.captureStream(0);
        let track = video.getVideoTracks()[0];
        if (!track?.requestFrame) {
          track?.stop();
          video = canvas.captureStream(fps);
          track = video.getVideoTracks()[0];
        }
        if (!track) throw new Error('Could not create a video capture track.');
        mix = this.#createAudioMix?.();
        const tracks = this.#createAudioMix ? mix.stream.getAudioTracks() : [];
        if (this.#createAudioMix && tracks.length !== 1) throw new Error('Could not capture the game audio mix.');
        const stream = new MediaStream([track, ...tracks]);
        recorder = new MediaRecorder(stream, {
          mimeType,
          videoBitsPerSecond: 5_000_000,
          audioBitsPerSecond: 128_000,
        });
        const session = {
          context, track, mix, recorder, mimeType, chunks: [], bytes: 0, frames: 0,
          firstMs: performance.now(), slot: -1, timer: 0, finishTimer: 0, note: '',
        };
        recorder.ondataavailable = event => this.#chunk(session, event.data);
        recorder.onerror = event => this.#fail(session, event.error?.message || 'The video encoder failed.');
        recorder.onstop = () => this.#finish(session);
        mix?.ready?.catch(error => this.#fail(session, error.message));
        mix?.sync?.();
        recorder.start(500);
        this.#session = session;
        session.timer = setTimeout(() => this.stop('Recording reached the two-minute limit.'), maxDurationMs);
      } catch (error) {
        if (recorder) recorder.ondataavailable = recorder.onerror = recorder.onstop = null;
        for (const track of video?.getTracks() ?? []) track.stop();
        mix?.release();
        this.#publish('error', error.message);
        return false;
      }
      this.#publish('recording', 'Recording');
      return true;
    }

    // Call synchronously after a successfully submitted viewport frame.
    frame(now = performance.now()) {
      const session = this.#session;
      if (this.#phase !== 'recording' || !session) return;
      const elapsed = now - session.firstMs;
      if (elapsed >= maxDurationMs) {
        this.stop('Recording reached the two-minute limit.');
        return;
      }
      const slot = Math.floor(elapsed * fps / 1000);
      const sourceWidth = this.#source.width, sourceHeight = this.#source.height;
      if (slot <= session.slot || !sourceWidth || !sourceHeight) return;
      session.slot = slot;
      try {
        session.mix?.sync?.();
        const scale = Math.min(width / sourceWidth, height / sourceHeight);
        const drawWidth = Math.round(sourceWidth * scale), drawHeight = Math.round(sourceHeight * scale);
        const context = session.context;
        context.fillStyle = '#000';
        context.fillRect(0, 0, width, height);
        context.drawImage(this.#source, Math.floor((width - drawWidth) / 2),
          Math.floor((height - drawHeight) / 2), drawWidth, drawHeight);
        session.track.requestFrame?.();
        ++session.frames;
      } catch (error) {
        this.#fail(session, error.message);
      }
    }

    stop(note = '') {
      const session = this.#session;
      if (!session || this.#phase !== 'recording') return false;
      session.note = note;
      clearTimeout(session.timer);
      this.#publish('finishing', 'Saving clip…');
      try {
        if (session.recorder.state !== 'inactive') session.recorder.stop();
        session.finishTimer = setTimeout(() => this.#fail(session, 'The encoder did not finish the clip.'), 10000);
      } catch (error) {
        this.#fail(session, error.message);
      }
      return true;
    }

    #chunk(session, blob) {
      if (session !== this.#session || !blob.size) return;
      if (session.bytes + blob.size > maxBytes) {
        this.#fail(session, 'The encoded clip exceeded 128 MiB.');
        return;
      }
      session.chunks.push(blob);
      session.bytes += blob.size;
      if (session.bytes >= maxBytes - finalizeReserve) this.stop('Recording reached its file size limit.');
    }

    #release(session) {
      this.#session = null;
      clearTimeout(session.timer);
      clearTimeout(session.finishTimer);
      const {recorder, track, mix} = session;
      recorder.ondataavailable = recorder.onerror = recorder.onstop = null;
      if (recorder.state !== 'inactive') {
        try { recorder.stop(); } catch {}
      }
      track.stop();
      mix?.release();
    }

    #finish(session) {
      if (session !== this.#session) return;
      if (!session.frames || !session.bytes) {
        this.#fail(session, 'The clip has no recorded frames.');
        return;
      }
      const type = session.recorder.mimeType || session.chunks[0].type || session.mimeType;
      const extension = type.startsWith('video/mp4') ? 'mp4' : 'webm';
      const timestamp = new Date().toISOString().slice(0, 19).replace(/[T:]/g, '-');
      const blob = new Blob(session.chunks, {type});
      this.#clip = Object.freeze({blob, filename: `gameplay-${timestamp}.${extension}`, frames: session.frames});
      this.#release(session);
      this.#publish('ready', session.note || 'Clip ready to download.');
    }

    #fail(session, message) {
      if (session !== this.#session) return;
      this.#release(session);
      this.#publish('error', message || 'Recording failed.');
    }

    dispose() {
      if (this.#session) this.#release(this.#session);
      this.#clip = null;
      this.#publish('disposed');
    }
  }

  window.EngineClipRecorder = Object.freeze({Recorder});
})();
