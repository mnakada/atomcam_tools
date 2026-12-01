#include <stdio.h>
#include <stdarg.h>
#include <string.h>

// iCamera_app (netServ.c) writes its own DNS servers to /etc/resolv.conf with shell commands made by
// sprintf: netserv_init and the switch to the station mode empty the file with
//   echo "# HUALAI DNS #" > /etc/resolv.conf
// and after DHCP it adds the servers fixed in init_net (8.8.8.8, 8.8.4.4) with
//   echo "nameserver %s" >> /etc/resolv.conf
// This replaces the DNS servers from DHCP (udhcpc writes them to the same file), so on a network that
// only allows its own DNS server (a Pi-hole enforced by the router, for example) no name is resolved.
// The commands are replaced with a no-op, so the servers from DHCP are kept.

static const char *ResolvConfCommands[] = {
  "echo \"# HUALAI DNS #\" > %s",
  "echo \"nameserver %s\" >> %s",
  NULL
};

int sprintf(char *str, const char *format, ...) {

  if(format && (format[0] == 'e')) {
    for(int i = 0; ResolvConfCommands[i]; i++) {
      if(!strcmp(format, ResolvConfCommands[i])) {
        static int logged = 0;
        if(!logged) fprintf(stderr, "[resolv.conf] keep the DNS servers from DHCP\n");
        logged = 1;
        strcpy(str, ":");
        return 1;
      }
    }
  }

  va_list args;
  va_start(args, format);
  int ret = vsprintf(str, format, args);
  va_end(args);
  return ret;
}
