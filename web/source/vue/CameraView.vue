<template>
  <div>
    <video v-show="playing" ref="video" muted autoplay playsinline />
    <img v-if="!playing && image" :src="image">
  </div>
</template>

<script>
  import axios from 'axios';

  // カメラの映像。video.cgiのH.264(fMP4)をMSEで再生し、再生が始まるまでと再生できない時はJPEGを定期取得して表示する
  const JPEG_INTERVAL = 500;
  const NO_DATA_TIMEOUT = 6000;   // これだけデータが来なければ接続し直す
  const RETRY_INTERVAL = 2000;
  const RETRY_INTERVAL_MAX = 5000; // 映像が戻ったのに静止画のままの時間を短くする
  const DELAY_SEEK = 1.2;         // 遅れ[秒]がこれを超えたら最新の位置に飛ばす
  const DELAY_FAST = 0.6;         // これを超えたら少し速く再生して追いつく
  const DELAY_TARGET = 0.3;
  const KEEP_BUFFER = 5;          // 再生済みの部分を残す秒数

  export default {
    data() {
      return {
        playing: false,
        image: null,
      };
    },
    mounted() {
      this.retryInterval = RETRY_INTERVAL;
      document.addEventListener('visibilitychange', this.VisibilityChangeEvent);
      this.VisibilityChangeEvent();
    },
    beforeDestroy() {
      document.removeEventListener('visibilitychange', this.VisibilityChangeEvent);
      this.destroyed = true;
      this.Stop();
      if(this.image) window.URL.revokeObjectURL(this.image);
    },
    methods: {
      // タブが見えていない間は映像もJPEGも止める
      VisibilityChangeEvent() {
        this.Stop();
        if(document.hidden) return;
        this.StillImageInterval();
        this.StartVideo();
      },
      Stop() {
        this.StopStillImage();
        this.StopVideo();
      },

      async StillImageInterval() {
        clearTimeout(this.imageTimeout);
        const request = this.imageRequest = {};
        const image = await axios.get('./cgi-bin/get_jpeg.cgi', { responseType: 'arraybuffer' }).catch(err => {
          // eslint-disable-next-line no-console
          console.log('axios.get ./cgi-bin/get_jpeg.cgi', err);
        });
        // 通信が遅い時に後から届いた古い画像は、表示が過去に戻るので使わない
        if(this.destroyed || (request !== this.imageRequest)) return;
        if(image && image.data) this.SetImage(window.URL.createObjectURL(new Blob([image.data], { type: 'image/jpeg' })));
        clearTimeout(this.imageTimeout);
        if(this.playing || document.hidden) return;
        this.imageTimeout = setTimeout(this.StillImageInterval, JPEG_INTERVAL);
      },

      StopStillImage() {
        clearTimeout(this.imageTimeout);
        this.imageRequest = null;
      },
      SetImage(image) {
        // 前の画像のBlob URLを解放しないとBlobがメモリに溜まり続ける
        const oldImage = this.image;
        this.image = image;
        if(oldImage) this.$nextTick(() => window.URL.revokeObjectURL(oldImage));
      },
      // 映像の最後のコマを、次のJPEGが届くまで表示する。残っているJPEGは映像が始まる前の古い画像
      KeepLastFrame() {
        const video = this.$refs.video;
        if(!this.playing || !video || !video.videoWidth || (video.readyState < 2)) return; // 2: HAVE_CURRENT_DATA
        const canvas = document.createElement('canvas');
        canvas.width = video.videoWidth;
        canvas.height = video.videoHeight;
        canvas.getContext('2d').drawImage(video, 0, 0);
        this.SetImage(canvas.toDataURL('image/jpeg'));
      },

      StopVideo() {
        this.KeepLastFrame();
        clearTimeout(this.retryTimeout);
        clearTimeout(this.dataTimeout);
        if(this.abort) this.abort.abort();
        this.abort = null;
        const video = this.$refs.video;
        if(video && video.src) {
          video.removeAttribute('src');
          video.load();
        }
        this.playing = false;
      },
      // 再生が止まったらJPEGに戻し、しばらくして映像につなぎ直す
      RetryVideo() {
        this.StopVideo();
        if(this.destroyed || document.hidden) return;
        this.StillImageInterval();
        this.retryTimeout = setTimeout(this.StartVideo, this.retryInterval);
        this.retryInterval = Math.min(this.retryInterval * 2, RETRY_INTERVAL_MAX);
      },
      async StartVideo() {
        // iPhoneのSafariにはManagedMediaSourceしかない (iOS 17.1以降)
        const Source = window.ManagedMediaSource || window.MediaSource;
        if(!Source || !window.fetch || !window.AbortController) return;
        const abort = new AbortController();
        this.abort = abort;
        const watch = () => {
          clearTimeout(this.dataTimeout);
          this.dataTimeout = setTimeout(() => this.RetryVideo(), NO_DATA_TIMEOUT);
        };
        watch();
        try {
          const res = await fetch('./cgi-bin/video.cgi', { signal: abort.signal, cache: 'no-store' });
          if(!res.ok) throw new Error(`video.cgi ${res.status}`);
          const type = res.headers.get('Content-Type');
          if(!Source.isTypeSupported(type)) {
            // JPEGのまま
            clearTimeout(this.dataTimeout);
            abort.abort();
            return;
          }
          this.StopStillImage(); // これより後のJPEGは映像の始まりより新しい事がある
          const buffer = await this.OpenBuffer(new Source(), type, abort);
          const reader = res.body.getReader();
          for(;;) {
            const { done, value } = await reader.read();
            if(abort.signal.aborted) return;
            if(done) throw new Error('video.cgi closed');
            watch();
            await this.Append(buffer, value);
            if(abort.signal.aborted) return;
            this.KeepDelay(buffer);
          }
        } catch(err) {
          if(abort.signal.aborted) return;
          // eslint-disable-next-line no-console
          console.log('video', err);
          this.RetryVideo();
        }
      },
      OpenBuffer(source, type, abort) {
        const video = this.$refs.video;
        video.disableRemotePlayback = true; // ManagedMediaSourceに必要
        video.onplaying = () => {
          if(abort.signal.aborted) return;
          this.playing = true;
          this.retryInterval = RETRY_INTERVAL;
        };
        video.onerror = () => {
          if(!abort.signal.aborted) this.RetryVideo();
        };
        return new Promise((resolve, reject) => {
          const url = window.URL.createObjectURL(source);
          source.addEventListener('sourceopen', () => {
            window.URL.revokeObjectURL(url);
            try {
              resolve(source.addSourceBuffer(type));
            } catch(err) {
              reject(err);
            }
          }, { once: true });
          video.src = url;
        });
      },
      Update(buffer, func) {
        return new Promise((resolve, reject) => {
          const done = event => {
            buffer.removeEventListener('updateend', done);
            buffer.removeEventListener('error', done);
            (event.type === 'error') ? reject(new Error('SourceBuffer')) : resolve();
          };
          buffer.addEventListener('updateend', done);
          buffer.addEventListener('error', done);
          func();
        });
      },
      async Append(buffer, data) {
        await this.Update(buffer, () => buffer.appendBuffer(data));
        const ranges = buffer.buffered;
        const end = this.$refs.video.currentTime - KEEP_BUFFER;
        // 毎回消さず、ある程度溜まってから消す
        if(ranges.length && (ranges.start(0) < end - KEEP_BUFFER)) {
          await this.Update(buffer, () => buffer.remove(0, end));
        }
      },
      KeepDelay(buffer) {
        const video = this.$refs.video;
        const ranges = buffer.buffered;
        if(!video || !ranges.length) return;
        const delay = ranges.end(ranges.length - 1) - video.currentTime;
        if(delay > DELAY_SEEK) {
          video.currentTime += delay - DELAY_TARGET;
          video.playbackRate = 1;
        } else if(delay > DELAY_FAST) {
          video.playbackRate = 1.1;
        } else if(delay < DELAY_TARGET) {
          video.playbackRate = 1;
        }
        if(video.paused) video.play().catch(() => {});
      },
    },
  };
</script>

<style scoped>
  video, img {
    display: block;
    width: 100%;
  }
</style>
