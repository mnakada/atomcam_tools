#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>
#include <netdb.h>
#include <pthread.h>
#include <time.h>
#include <errno.h>

// iCamera_app judges the network by resolving these names (test_conn_cloud_by_url in netServ.c).
// When both fail it goes offline, and then alarm_event_handle drops every alarm, so nothing is
// recorded to alarm_record while the router has no internet (#142).
// If the name cannot be resolved, answer 127.0.0.1: the check passes, and a connection to the cloud
// fails at once, so curl.c answers the alarm post locally.
// netserv_get_ip_by_domain also fails when getaddrinfo takes more than 25 seconds, which happens when
// the DNS servers do not answer (about 30 seconds with two servers), so these names wait at most
// RESOLVE_TIMEOUT_SEC for the answer and then use 127.0.0.1 too.
static const char *CloudHosts[] = {
  "www.google.com",
  "device-api.atomtech.co.jp",
  NULL
};

#define RESOLVE_TIMEOUT_SEC 5
#define RESOLVE_STACK_SIZE  (128 * 1024)

static int (*real_getaddrinfo)(const char *node, const char *service, const struct addrinfo *hints, struct addrinfo **res);

// a lookup in its own thread; freed by the caller, or by the thread when the caller has stopped waiting
struct ResolveSt {
  char *node;
  char *service;
  struct addrinfo hints;
  int hasHints;
  struct addrinfo *res;
  int ret;
  int done;
  int abandoned;
};

static pthread_mutex_t ResolveMutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ResolveCond = PTHREAD_COND_INITIALIZER;

static void FreeResolve(struct ResolveSt *r) {

  free(r->node);
  free(r->service);
  free(r);
}

static void *ResolveThread(void *arg) {

  struct ResolveSt *r = arg;
  struct addrinfo *res = NULL;
  int ret = real_getaddrinfo(r->node, r->service, r->hasHints ? &r->hints : NULL, &res);

  pthread_mutex_lock(&ResolveMutex);
  if(r->abandoned) {
    pthread_mutex_unlock(&ResolveMutex);
    if(!ret && res) freeaddrinfo(res);
    FreeResolve(r);
    return NULL;
  }
  r->ret = ret;
  r->res = res;
  r->done = 1;
  pthread_cond_broadcast(&ResolveCond);
  pthread_mutex_unlock(&ResolveMutex);
  return NULL;
}

// getaddrinfo that gives up after RESOLVE_TIMEOUT_SEC (EAI_AGAIN)
static int GetAddrInfoWithTimeout(const char *node, const char *service, const struct addrinfo *hints, struct addrinfo **res) {

  struct ResolveSt *r = calloc(1, sizeof(struct ResolveSt));
  if(!r) return real_getaddrinfo(node, service, hints, res);
  r->node = strdup(node);
  r->service = service ? strdup(service) : NULL;
  if(hints) {
    r->hints = *hints;
    r->hints.ai_addr = NULL;
    r->hints.ai_canonname = NULL;
    r->hints.ai_next = NULL;
    r->hasHints = 1;
  }
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  pthread_attr_setstacksize(&attr, RESOLVE_STACK_SIZE);
  pthread_t thread;
  if(!r->node || (service && !r->service) || pthread_create(&thread, &attr, ResolveThread, r)) {
    pthread_attr_destroy(&attr);
    FreeResolve(r);
    return real_getaddrinfo(node, service, hints, res);
  }
  pthread_attr_destroy(&attr);

  struct timespec timeout;
  clock_gettime(CLOCK_REALTIME, &timeout);
  timeout.tv_sec += RESOLVE_TIMEOUT_SEC;
  pthread_mutex_lock(&ResolveMutex);
  while(!r->done) {
    if(pthread_cond_timedwait(&ResolveCond, &ResolveMutex, &timeout) == ETIMEDOUT) break;
  }
  if(!r->done) {
    r->abandoned = 1;
    pthread_mutex_unlock(&ResolveMutex);
    return EAI_AGAIN;
  }
  pthread_mutex_unlock(&ResolveMutex);
  int ret = r->ret;
  *res = r->res;
  FreeResolve(r);
  return ret;
}

int getaddrinfo(const char *node, const char *service, const struct addrinfo *hints, struct addrinfo **res) {

  // as the other hooks: RTLD_NEXT is not available without _GNU_SOURCE in this toolchain
  if(!real_getaddrinfo) real_getaddrinfo = dlsym(dlopen("/lib/libc.so.0", RTLD_LAZY), "getaddrinfo");
  if(!real_getaddrinfo) return EAI_FAIL;
  if(!node) return real_getaddrinfo(node, service, hints, res);

  for(int i = 0; CloudHosts[i]; i++) {
    if(!strcmp(node, CloudHosts[i])) {
      int ret = GetAddrInfoWithTimeout(node, service, hints, res);
      // log each change, so that tools.log shows when the internet went away and came back
      static int faked[sizeof(CloudHosts) / sizeof(CloudHosts[0])];
      if(!ret) {
        if(faked[i]) fprintf(stderr, "[getaddrinfo] %s resolved again\n", node);
        faked[i] = 0;
        return ret;
      }
      struct addrinfo local;
      memset(&local, 0, sizeof(local));
      local.ai_family = AF_INET;
      local.ai_socktype = hints ? hints->ai_socktype : 0;
      local.ai_protocol = hints ? hints->ai_protocol : 0;
      local.ai_flags = AI_NUMERICHOST;
      int ret2 = real_getaddrinfo("127.0.0.1", service, &local, res);
      if(!ret2) {
        if(!faked[i]) fprintf(stderr, "[getaddrinfo] %s cannot be resolved (%d), use 127.0.0.1\n", node, ret);
        faked[i] = 1;
        return 0;
      }
      return ret;
    }
  }
  return real_getaddrinfo(node, service, hints, res);
}
