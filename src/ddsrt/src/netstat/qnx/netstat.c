#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <inttypes.h>

#include <sys/neutrino.h>
#if _NTO_VERSION < 800
#include <devctl.h>
#include <sys/ioctl.h>
#include <sys/dcmd_io-net.h>
#include <net/if.h>
#include <net/ifdrvcom.h>
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <net/if.h>
#include <ifaddrs.h>
#endif

#include <dds/ddsrt/heap.h>
#include <dds/ddsrt/string.h>
#include <dds/ddsrt/netstat.h>
#include <dds/ddsrt/log.h>

struct ddsrt_netstat_control {
  char *name;
};

#if _NTO_VERSION < 800
dds_return_t ddsrt_netstat_get (struct ddsrt_netstat_control *control, struct ddsrt_netstat *stats)
{
  struct drvcom_stats dstats;
  nic_stats_t *ifstats;
  int s;

  if ((s = socket(AF_INET, SOCK_DGRAM, 0)) == -1) {
    return DDS_RETCODE_ERROR;
  }

  (void)strncpy(dstats.dcom_cmd.ifdc_name, control->name, IFNAMSIZ);
  dstats.dcom_cmd.ifdc_cmd = DRVCOM_STATS;
  dstats.dcom_cmd.ifdc_len = sizeof(*ifstats);
  ifstats = &dstats.dcom_stats;

  if (devctl(s, SIOCGDRVCOM, &dstats, sizeof(dstats), 0) != EOK) {
    DDS_ERROR("devctl() failed for SIOCGDRVCOM for if '%s': %s\n", 
      dstats.dcom_cmd.ifdc_name, strerror(errno));
    close(s);
    return DDS_RETCODE_ERROR;
  }
  stats->ipkt = ifstats->rxed_ok;
  stats->opkt = ifstats->txed_ok;
  stats->ibytes = ifstats->octets_rxed_ok;
  stats->obytes = ifstats->octets_txed_ok;
  
  close(s);
  return DDS_RETCODE_OK;
}
#else
/* The network stack of QNX 8.0 is based on FreeBSD and doesn't support SIOCGDRVCOM */
dds_return_t ddsrt_netstat_get (struct ddsrt_netstat_control *control, struct ddsrt_netstat *stats)
{
  struct ifaddrs *ifas;
  dds_return_t ret = DDS_RETCODE_NOT_FOUND;

  if (getifaddrs (&ifas) != 0)
    return DDS_RETCODE_ERROR;

  for (const struct ifaddrs *ifa = ifas; ifa != NULL; ifa = ifa->ifa_next)
  {
    if (ifa->ifa_addr != NULL && ifa->ifa_addr->sa_family == AF_LINK &&
        ifa->ifa_data != NULL && strcmp (ifa->ifa_name, control->name) == 0)
    {
      const struct if_data *data = ifa->ifa_data;
      stats->ipkt = data->ifi_ipackets;
      stats->opkt = data->ifi_opackets;
      stats->ibytes = data->ifi_ibytes;
      stats->obytes = data->ifi_obytes;
      ret = DDS_RETCODE_OK;
      break;
    }
  }
  freeifaddrs (ifas);
  return ret;
}
#endif

dds_return_t ddsrt_netstat_new (struct ddsrt_netstat_control **control, const char *device)
{
  struct ddsrt_netstat_control *c = ddsrt_malloc (sizeof (*c));
  struct ddsrt_netstat dummy;
  c->name = ddsrt_strdup (device);
  if (ddsrt_netstat_get (c, &dummy) != DDS_RETCODE_OK)
  {
    ddsrt_free (c->name);
    ddsrt_free (c);
    *control = NULL;
    return DDS_RETCODE_ERROR;
  }
  else
  {
    *control = c;
    return DDS_RETCODE_OK;
  }
}

dds_return_t ddsrt_netstat_free (struct ddsrt_netstat_control *control)
{
  ddsrt_free (control->name);
  ddsrt_free (control);
  return DDS_RETCODE_OK;
}
