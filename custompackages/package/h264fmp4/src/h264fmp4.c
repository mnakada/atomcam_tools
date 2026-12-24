// CGI program: streams the H.264 of /dev/video0 (v4l2loopback, written by libcallback) as fragmented MP4.
//
// Each frame becomes one moof + mdat, so the browser gets it without waiting for the rest of the GOP. Nothing is
// encoded here. The output starts on a keyframe, and after lost frames it continues from the next keyframe.
// The timestamps are continuous even if frames are lost: the browser never sees a gap in the buffer, and the
// web page keeps the delay short by itself.
//
// usage: h264fmp4 [device]   (the option is for tests)

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>

#define DEVICE         "/dev/video0"
#define HACK_INI       "/tmp/hack.ini"
#define LOCK_FILE      "/tmp/h264fmp4.%d"
#define COMMAND_PORT   4000
#define MAX_VIEWERS    4              // v4l2loopback allows 10 openers, including libcallback and v4l2rtspserver
#define MAX_FRAME      (1024 * 1024)  // as MaxFrameSize of libcallback/video_callback.c
#define MAX_NALS       32
#define MAX_PARAM_SET  256
#define TIMEOUT_MS     4000           // no frame for this time: stop, and the web page connects again
#define SLOW_WRITE_MS  100            // the frames coming during such a write may be lost
#define TIMESCALE      90000
#define FIRST_PERIOD   (TIMESCALE / 20)

#define NAL_SLICE      1
#define NAL_IDR        5
#define NAL_SPS        7
#define NAL_PPS        8
#define NAL_AUD        9

struct nal {
  const uint8_t *data;
  size_t size;
};

struct param_set {
  uint8_t data[MAX_PARAM_SET];
  size_t size;
};

static volatile sig_atomic_t Stop = 0;
static int Locks[MAX_VIEWERS];

static void on_signal(int sig) {
  (void)sig;
  Stop = 1;
}

static int64_t now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

// ---- number of viewers, and the capture switch of libcallback ----

static int try_lock(int no) {
  char path[32];
  snprintf(path, sizeof(path), LOCK_FILE, no);
  int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0666);
  if(fd < 0) return -1;
  if(!flock(fd, LOCK_EX | LOCK_NB)) return fd;
  close(fd);
  return -1;
}

static int enter(void) {
  for(int i = 0; i < MAX_VIEWERS; i++) Locks[i] = -1;
  for(int i = 0; i < MAX_VIEWERS; i++) {
    Locks[i] = try_lock(i);
    if(Locks[i] >= 0) return 0;
  }
  return -1;
}

static int is_last_viewer(void) {
  for(int i = 0; i < MAX_VIEWERS; i++) {
    if(Locks[i] < 0) Locks[i] = try_lock(i);
    if(Locks[i] < 0) return 0;
  }
  return 1;
}

// returns 1 if the answer begins with expect
static int command(const char *cmd, const char *expect) {
  int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if(fd < 0) return 0;
  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons(COMMAND_PORT);
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  struct timeval timeout = { 3, 0 };
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
  char res[64];
  ssize_t len = -1;
  if(!connect(fd, (struct sockaddr *)&addr, sizeof(addr)) && (write(fd, cmd, strlen(cmd)) == (ssize_t)strlen(cmd))) {
    len = read(fd, res, sizeof(res) - 1);
  }
  close(fd);
  if(len < 0) return 0;
  res[len] = '\0';
  return !strncmp(res, expect, strlen(expect));
}

static int is_rtsp_on(void) {
  FILE *fp = fopen(HACK_INI, "r");
  if(!fp) return 1;
  char buf[256];
  int on = 0;
  while(fgets(buf, sizeof(buf), fp)) {
    if(!strncmp(buf, "RTSP_VIDEO0=on", 14)) on = 1;
  }
  fclose(fp);
  return on;
}

// ---- H.264 ----

static int split_nals(const uint8_t *p, size_t size, struct nal *nals) {
  const uint8_t *end = p + size;
  const uint8_t *start = NULL;
  int n = 0;
  while(p < end) {
    // the 1 of a start code
    const uint8_t *one = memchr(p, 1, end - p);
    while(one && ((one - p < 2) || one[-1] || one[-2])) one = (one + 1 < end) ? memchr(one + 1, 1, end - one - 1) : NULL;
    const uint8_t *tail = one ? one - 2 : end;
    if(start) {
      while((tail > start) && !tail[-1]) tail--; // zeros before the start code
      if((tail > start) && (n < MAX_NALS)) {
        nals[n].data = start;
        nals[n].size = tail - start;
        n++;
      }
    }
    if(!one) break;
    start = p = one + 1;
  }
  return n;
}

struct bits {
  uint8_t data[64]; // without the emulation prevention bytes
  unsigned int size;
  unsigned int pos;
};

static void bits_init(struct bits *b, const struct nal *nal) {
  b->size = 0;
  b->pos = 0;
  int zeros = 0;
  for(size_t i = 1; (i < nal->size) && (b->size < sizeof(b->data)); i++) {
    uint8_t c = nal->data[i];
    if((zeros >= 2) && (c == 3)) {
      zeros = 0;
      continue;
    }
    zeros = c ? 0 : zeros + 1;
    b->data[b->size++] = c;
  }
}

static unsigned int get_bits(struct bits *b, int n) {
  unsigned int v = 0;
  while(n--) {
    int bit = (b->pos / 8 < b->size) ? (b->data[b->pos / 8] >> (7 - b->pos % 8)) & 1 : 0;
    b->pos++;
    v = (v << 1) | bit;
  }
  return v;
}

static unsigned int get_ue(struct bits *b) {
  int zeros = 0;
  while((zeros < 31) && (b->pos / 8 < b->size) && !get_bits(b, 1)) zeros++;
  return (1u << zeros) - 1 + get_bits(b, zeros);
}

// bit length of frame_num, 0 if the SPS is not supported
static int frame_num_bits(const struct param_set *sps) {
  struct nal nal = { sps->data, sps->size };
  struct bits b;
  bits_init(&b, &nal);
  unsigned int profile = get_bits(&b, 8);
  get_bits(&b, 16);
  get_ue(&b); // seq_parameter_set_id
  if((profile == 100) || (profile == 110) || (profile == 122) || (profile == 244)) {
    if(get_ue(&b) == 3) get_bits(&b, 1);
    get_ue(&b);
    get_ue(&b);
    get_bits(&b, 1);
    if(get_bits(&b, 1)) return 0; // scaling matrix
  }
  unsigned int len = get_ue(&b) + 4;
  return (len <= 16) ? (int)len : 0;
}

static unsigned int frame_num(const struct nal *slice, int len) {
  struct bits b;
  bits_init(&b, slice);
  get_ue(&b); // first_mb_in_slice
  get_ue(&b); // slice_type
  get_ue(&b); // pic_parameter_set_id
  return get_bits(&b, len);
}

// 1: changed, -1: too big
static int store(struct param_set *set, const struct nal *nal) {
  if((set->size == nal->size) && !memcmp(set->data, nal->data, nal->size)) return 0;
  if((nal->size > sizeof(set->data)) || (nal->size < 4)) return -1;
  memcpy(set->data, nal->data, nal->size);
  set->size = nal->size;
  return 1;
}

// ---- MP4 ----

struct buf {
  uint8_t data[2048];
  size_t size;
};

static void put(struct buf *b, const void *p, size_t size) {
  if(b->size + size > sizeof(b->data)) abort();
  memcpy(b->data + b->size, p, size);
  b->size += size;
}

static void put8(struct buf *b, uint8_t v) { put(b, &v, 1); }
static void put16(struct buf *b, uint16_t v) { v = htons(v); put(b, &v, 2); }
static void put32(struct buf *b, uint32_t v) { v = htonl(v); put(b, &v, 4); }
static void zero(struct buf *b, int n) { while(n--) put8(b, 0); }

static size_t box(struct buf *b, const char *type) {
  size_t pos = b->size;
  put32(b, 0);
  put(b, type, 4);
  return pos;
}

static size_t full_box(struct buf *b, const char *type, uint32_t version_flags) {
  size_t pos = box(b, type);
  put32(b, version_flags);
  return pos;
}

static void end(struct buf *b, size_t pos) {
  uint32_t size = htonl(b->size - pos);
  memcpy(b->data + pos, &size, 4);
}

static void matrix(struct buf *b) {
  static const uint32_t m[9] = { 0x10000, 0, 0, 0, 0x10000, 0, 0, 0, 0x40000000 };
  for(int i = 0; i < 9; i++) put32(b, m[i]);
}

static void make_init(struct buf *b, const struct param_set *sps, const struct param_set *pps) {
  const int width = 1920, height = 1080; // ch0 is always 1080p, and the decoder uses the size in the SPS

  size_t ftyp = box(b, "ftyp");
  put(b, "iso5", 4);
  put32(b, 0x200);
  put(b, "iso5iso6mp41", 12);
  end(b, ftyp);

  size_t moov = box(b, "moov");
  size_t mvhd = full_box(b, "mvhd", 0);
  zero(b, 8);
  put32(b, TIMESCALE);
  put32(b, 0);
  put32(b, 0x10000);
  put16(b, 0x100);
  zero(b, 10);
  matrix(b);
  zero(b, 24);
  put32(b, 2);
  end(b, mvhd);

  size_t trak = box(b, "trak");
  size_t tkhd = full_box(b, "tkhd", 3);
  zero(b, 8);
  put32(b, 1);
  zero(b, 4 + 4 + 8 + 8);
  matrix(b);
  put32(b, width << 16);
  put32(b, height << 16);
  end(b, tkhd);

  size_t mdia = box(b, "mdia");
  size_t mdhd = full_box(b, "mdhd", 0);
  zero(b, 8);
  put32(b, TIMESCALE);
  put32(b, 0);
  put16(b, 0x55c4); // und
  put16(b, 0);
  end(b, mdhd);
  size_t hdlr = full_box(b, "hdlr", 0);
  put32(b, 0);
  put(b, "vide", 4);
  zero(b, 12);
  put(b, "video", 6);
  end(b, hdlr);

  size_t minf = box(b, "minf");
  size_t vmhd = full_box(b, "vmhd", 1);
  zero(b, 8);
  end(b, vmhd);
  size_t dinf = box(b, "dinf");
  size_t dref = full_box(b, "dref", 0);
  put32(b, 1);
  end(b, full_box(b, "url ", 1));
  end(b, dref);
  end(b, dinf);

  size_t stbl = box(b, "stbl");
  size_t stsd = full_box(b, "stsd", 0);
  put32(b, 1);
  size_t avc1 = box(b, "avc1");
  zero(b, 6);
  put16(b, 1);
  zero(b, 16);
  put16(b, width);
  put16(b, height);
  put32(b, 0x480000);
  put32(b, 0x480000);
  put32(b, 0);
  put16(b, 1);
  zero(b, 32);
  put16(b, 0x18);
  put16(b, 0xffff);
  size_t avcC = box(b, "avcC");
  put8(b, 1);
  put(b, sps->data + 1, 3);
  put8(b, 0xff); // 4 bytes for the size of a NAL
  put8(b, 0xe1);
  put16(b, sps->size);
  put(b, sps->data, sps->size);
  put8(b, 1);
  put16(b, pps->size);
  put(b, pps->data, pps->size);
  if((sps->data[1] == 100) || (sps->data[1] == 110) || (sps->data[1] == 122)) {
    put32(b, 0xfdf8f800); // 4:2:0, 8 bits, no SPS extension
  }
  end(b, avcC);
  end(b, avc1);
  end(b, stsd);
  size_t stts = full_box(b, "stts", 0);
  put32(b, 0);
  end(b, stts);
  size_t stsc = full_box(b, "stsc", 0);
  put32(b, 0);
  end(b, stsc);
  size_t stsz = full_box(b, "stsz", 0);
  zero(b, 8);
  end(b, stsz);
  size_t stco = full_box(b, "stco", 0);
  put32(b, 0);
  end(b, stco);
  end(b, stbl);
  end(b, minf);
  end(b, mdia);
  end(b, trak);

  size_t mvex = box(b, "mvex");
  size_t trex = full_box(b, "trex", 0);
  put32(b, 1);
  put32(b, 1);
  zero(b, 12);
  end(b, trex);
  end(b, mvex);
  end(b, moov);
}

static void make_moof(struct buf *b, uint32_t sequence, uint64_t time, uint32_t duration, uint32_t size, int key) {
  size_t moof = box(b, "moof");
  size_t mfhd = full_box(b, "mfhd", 0);
  put32(b, sequence);
  end(b, mfhd);
  size_t traf = box(b, "traf");
  size_t tfhd = full_box(b, "tfhd", 0x020000); // default-base-is-moof
  put32(b, 1);
  end(b, tfhd);
  size_t tfdt = full_box(b, "tfdt", 0x01000000);
  put32(b, time >> 32);
  put32(b, time);
  end(b, tfdt);
  size_t trun = full_box(b, "trun", 0x000701); // data offset, duration, size and flags
  put32(b, 1);
  size_t offset = b->size;
  put32(b, 0);
  put32(b, duration);
  put32(b, size);
  put32(b, key ? 0x02000000 : 0x01010000);
  end(b, trun);
  end(b, traf);
  end(b, moof);
  uint32_t v = htonl(b->size + 8);
  memcpy(b->data + offset, &v, 4);
  put32(b, size + 8);
  put(b, "mdat", 4);
}

static int write_all(struct iovec *iov, int count) {
  while(count) {
    ssize_t len = writev(STDOUT_FILENO, iov, count);
    if(len < 0) {
      if((errno == EINTR) && !Stop) continue;
      return -1;
    }
    while(count && ((size_t)len >= iov->iov_len)) {
      len -= iov->iov_len;
      iov++;
      count--;
    }
    if(count) {
      iov->iov_base = (uint8_t *)iov->iov_base + len;
      iov->iov_len -= len;
    }
  }
  return 0;
}

static int write_buf(const void *p, size_t size) {
  struct iovec iov = { (void *)p, size };
  return write_all(&iov, 1);
}

// ---- main loop ----

static int stream(int fd) {
  static uint8_t frame[MAX_FRAME];
  static struct param_set sps, pps;
  int started = 0;       // the header is sent
  int resync = 1;        // waiting for a keyframe
  int num_bits = 0;
  unsigned int last_num = 0;
  int last_ref = 0;
  uint32_t sequence = 0;
  uint64_t time = 0;     // of the next frame
  uint32_t period = FIRST_PERIOD;
  int64_t last_ms = 0;   // arrival of the last frame
  int64_t base_ms = 0;   // arrival time that corresponds to time 0
  int64_t limit = now_ms() + TIMEOUT_MS;

  // Become a reader of v4l2loopback: without one the frames are thrown away, and poll() does not wait.
  // It fails until libcallback has opened the device.
  int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  while(ioctl(fd, VIDIOC_STREAMON, &type)) {
    if(Stop || (errno != EIO) || (now_ms() > limit)) return 0;
    usleep(50000);
  }

  while(!Stop) {
    int64_t wait = limit - now_ms();
    if(wait <= 0) break;
    struct pollfd pfd = { fd, POLLIN, 0 };
    int res = poll(&pfd, 1, wait);
    if((res < 0) && (errno != EINTR)) break;
    if(res <= 0) continue;
    ssize_t len = read(fd, frame, sizeof(frame));
    if(len < 0) {
      if((errno == EAGAIN) || (errno == EINTR)) continue;
      break;
    }
    int64_t arrival = now_ms();

    struct nal nals[MAX_NALS];
    int n = split_nals(frame, len, nals);
    uint32_t sizes[MAX_NALS];
    struct iovec iov[1 + MAX_NALS * 2];
    int count = 1;
    uint32_t size = 0;
    int key = 0;
    int changed = 0;
    const struct nal *slice = NULL;
    for(int i = 0; i < n; i++) {
      int type = nals[i].data[0] & 0x1f;
      if((type == NAL_SPS) || (type == NAL_PPS)) {
        int r = store((type == NAL_SPS) ? &sps : &pps, &nals[i]);
        if(r < 0) return started;
        changed |= r;
        continue;
      }
      if(type == NAL_AUD) continue;
      if((type == NAL_SLICE) || (type == NAL_IDR)) {
        if(!slice) slice = &nals[i];
        if(type == NAL_IDR) key = 1;
      }
      sizes[i] = htonl(nals[i].size);
      iov[count].iov_base = &sizes[i];
      iov[count++].iov_len = 4;
      iov[count].iov_base = (void *)nals[i].data;
      iov[count++].iov_len = nals[i].size;
      size += 4 + nals[i].size;
    }
    if(changed && started) break; // the encoder setting was changed: the web page connects again
    if(!slice) continue;
    if(changed) num_bits = frame_num_bits(&sps);

    // a lost frame breaks the picture until the next keyframe
    unsigned int num = num_bits ? frame_num(slice, num_bits) : 0;
    if(!key && !resync && num_bits) {
      unsigned int next = (last_num + 1) & ((1u << num_bits) - 1);
      if((num != next) && (last_ref || (num != last_num))) resync = 1;
    }
    last_num = num;
    last_ref = slice->data[0] & 0x60;
    if(!key && resync) continue;
    if(!sps.size || !pps.size) continue;

    if(!started) {
      char header[160];
      int hlen = snprintf(header, sizeof(header),
        "Cache-Control: no-store\r\nContent-Type: video/mp4; codecs=\"avc1.%02X%02X%02X\"\r\n\r\n",
        sps.data[1], sps.data[2], sps.data[3]);
      struct buf init = { .size = 0 };
      make_init(&init, &sps, &pps);
      if(write_buf(header, hlen) || write_buf(init.data, init.size)) return 1;
      started = 1;
    } else if(!resync) {
      int64_t delta = (arrival - last_ms) * (TIMESCALE / 1000);
      if(delta < TIMESCALE / 2) period = ((int64_t)period * 15 + delta) / 16;
    }
    // Follow the arrival times, but without a gap or an overlap: the end of a frame is the start of the next one.
    if(resync) base_ms = arrival - time / (TIMESCALE / 1000);
    resync = 0;
    last_ms = arrival;
    int64_t error = (arrival - base_ms) * (TIMESCALE / 1000) - (int64_t)time;
    int64_t duration = period + error / 8;
    if(duration < period / 2) duration = period / 2;
    if(duration > period * 2) duration = period * 2;

    struct buf moof = { .size = 0 };
    make_moof(&moof, ++sequence, time, duration, size, key);
    time += duration;
    iov[0].iov_base = moof.data;
    iov[0].iov_len = moof.size;
    if(write_all(iov, count)) return 1;
    int64_t done = now_ms();
    if(!num_bits && (done - arrival > SLOW_WRITE_MS)) resync = 1;
    limit = done + TIMEOUT_MS;
  }
  return started;
}

static int unavailable(const char *reason) {
  printf("Status: 503\r\nCache-Control: no-store\r\nContent-Type: text/plain\r\n\r\n%s\n", reason);
  return 1;
}

int main(int argc, char **argv) {
  struct sigaction sa;
  memset(&sa, 0, sizeof(sa));
  sa.sa_handler = on_signal; // without SA_RESTART
  sigaction(SIGTERM, &sa, NULL);
  sigaction(SIGINT, &sa, NULL);
  sa.sa_handler = SIG_IGN;
  sigaction(SIGPIPE, &sa, NULL);

  if(enter()) return unavailable("too many viewers");
  int fd = open((argc > 1) ? argv[1] : DEVICE, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
  if(fd < 0) return unavailable("no video device");
  if((argc < 2) && command("video 0\n", "off")) command("video 0 on\n", "ok");
  int started = stream(fd);
  close(fd);
  // Without RTSP nobody else needs the capture. A viewer that is just coming in switches it on again.
  if((argc < 2) && !is_rtsp_on() && is_last_viewer()) command("video 0 off\n", "ok");
  return started ? 0 : unavailable("no video");
}
