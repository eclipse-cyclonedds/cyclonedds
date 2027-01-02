// Copyright(c) 2025 ZettaScale Technology and others
//
// This program and the accompanying materials are made available under the
// terms of the Eclipse Public License v. 2.0 which is available at
// http://www.eclipse.org/legal/epl-2.0, or the Eclipse Distribution License
// v. 1.0 which is available at
// http://www.eclipse.org/org/documents/edl-v10.php.
//
// SPDX-License-Identifier: EPL-2.0 OR BSD-3-Clause

#include <stdio.h>
#include <ctype.h>

/* Define DDS_TEST_QNX_HIGH_FD when exercising the QNX backends on Linux. */
#if defined(__QNXNTO__) || defined(DDS_TEST_QNX_HIGH_FD)
#include <fcntl.h>
#include <unistd.h>
#include <sys/select.h>
#endif

#include "dds/ddsi/ddsi_protocol.h"
#include "dds/ddsi/ddsi_thread.h"
#include "dds/ddsrt/time.h"
#include "dds__guid.h"
#include "ddsi__tran.h"
#include "test_common.h"
#include "dds/ddsi/ddsi_entity_index.h"
#include "dds/ddsi/ddsi_proxy_participant.h"
#include "dds/ddsi/ddsi_addrset.h"

#include "dds/dds.h"
#include "dds/ddsrt/io.h"
#include "dds/ddsrt/heap.h"
#include "ddsi__addrset.h"

static ddsrt_atomic_uint32_t framing_errors;
static ddsrt_atomic_uint32_t blocked_read_fds[2]; /* socket number plus one, indexed by domain */

static void scan_tcp_log (void *ptr, const dds_log_data_t *data)
{
  (void) ptr;
  if (data->domid >= sizeof (blocked_read_fds) / sizeof (blocked_read_fds[0]))
    return;

  if (strstr (data->message, "framing error, dropping connection") != NULL)
    ddsrt_atomic_or32 (&framing_errors, 1u << data->domid);

  const char *blocked_read = strstr (data->message, "tcp blocked read: sock ");
  int fd;
  if (blocked_read && sscanf (blocked_read, "tcp blocked read: sock %d", &fd) == 1)
    ddsrt_atomic_st32 (&blocked_read_fds[data->domid], (uint32_t) fd + 1);
}

static void do_tcp (void (*action) (dds_entity_t rd, dds_entity_t wr, void *arg), void *arg)
{
  const char *config_fmt =
    "<General>"
    "  <Interfaces>"
    "    <NetworkInterface address=\"127.0.0.1\"/>"
    "  </Interfaces>"
    "  <Transport>tcp</Transport>"
    "</General>"
    "<Discovery>"
    "  <ExternalDomainId>0</ExternalDomainId>"
    "  <Tag>${CYCLONEDDS_PID}</Tag>"
    "  <Peers>"
    "    %s"
    "  </Peers>"
    "</Discovery>"
    "<TCP>"
    "  <Port>%d</Port>"
    "</TCP>"
    "<Tracing><Category>trace,tcp</Category><OutputFile>stdout</OutputFile></Tracing>";

  ddsrt_atomic_st32 (&framing_errors, 0);
  dds_set_log_sink (scan_tcp_log, NULL);
  dds_set_trace_sink (scan_tcp_log, NULL);

  // Start up a new domain listening to an ephemeral TCP port
  char *configs = NULL;
  (void) ddsrt_asprintf (&configs, config_fmt, "", 0);
  const dds_entity_t doms = dds_create_domain (0, configs);
  ddsrt_free (configs);

#ifdef DDS_HAS_TCP
  CU_ASSERT_GT_FATAL (doms, 0);
  struct ddsi_domaingv * const gvs = get_domaingv (doms);
  CU_ASSERT_NEQ_FATAL (gvs, NULL);

  // Create a second domain instance without a server socket and with the
  // first domain's ephemeral port as the peer
  char peerlocbuf[DDSI_LOCSTRLEN];
  char *peerstr = NULL;
  (void) ddsrt_asprintf (&peerstr, "<Peer address=\"%s\"/>", ddsi_locator_to_string (peerlocbuf, sizeof (peerlocbuf), &gvs->loc_meta_uc));
  char *configc = NULL;
  (void) ddsrt_asprintf (&configc, config_fmt, peerstr, -1);
  const dds_entity_t domc = dds_create_domain (1, configc);
  CU_ASSERT_GT_FATAL (domc, 0);
  ddsrt_free (configc);
  ddsrt_free (peerstr);

  const dds_entity_t pp_pub = dds_create_participant (0, NULL, NULL);
  CU_ASSERT_GT_FATAL (pp_pub, 0);
  const dds_entity_t pp_sub = dds_create_participant (1, NULL, NULL);
  CU_ASSERT_GT_FATAL (pp_sub, 0);
  char topicname[100];
  create_unique_topic_name ("tcp_basic", topicname, sizeof (topicname));
  dds_qos_t *qos = dds_create_qos ();
  dds_qset_reliability (qos, DDS_RELIABILITY_RELIABLE, DDS_INFINITY);
  const dds_entity_t tp_pub = dds_create_topic (pp_pub, &Space_Type1_desc, topicname, qos, NULL);
  const dds_entity_t tp_sub = dds_create_topic (pp_sub, &Space_Type1_desc, topicname, qos, NULL);
  dds_delete_qos (qos);

  const dds_entity_t wr = dds_create_writer (pp_pub, tp_pub, NULL, NULL);
  const dds_entity_t rd = dds_create_reader (pp_sub, tp_sub, NULL, NULL);
  sync_reader_writer (pp_sub, rd, pp_pub, wr);

  action (rd, wr, arg);

  dds_return_t rc;
  rc = dds_delete (domc);
  CU_ASSERT_EQ_FATAL (rc, 0);
  rc = dds_delete (doms);
  CU_ASSERT_EQ_FATAL (rc, 0);
#else // DDS_HAS_TCP
  (void) action;
  (void) arg;
  CU_ASSERT_LT_FATAL (doms, 0);
#endif // DDS_HAS_TCP

  dds_set_log_sink (scan_tcp_log, NULL);
  dds_set_trace_sink (scan_tcp_log, NULL);
}

static void do_basic_write (dds_entity_t rd, dds_entity_t wr, void *varg)
{
  (void) varg;

  dds_return_t rc;
  rc = dds_write (wr, &(Space_Type1){345,678,101});
  CU_ASSERT_EQ_FATAL (rc, 0);

  const dds_entity_t ws = dds_create_waitset (dds_get_participant (rd));
  CU_ASSERT_GT_FATAL (ws, 0);
  rc = dds_set_status_mask (rd, DDS_DATA_AVAILABLE_STATUS);
  CU_ASSERT_EQ_FATAL (rc, 0);
  rc = dds_waitset_attach (ws, rd, 0);
  CU_ASSERT_EQ_FATAL (rc, 0);
  rc = dds_waitset_wait (ws, NULL, 0, DDS_MSECS (5000));
  CU_ASSERT_EQ (rc, 1);

  Space_Type1 sample;
  void *rawsample = &sample;
  dds_sample_info_t si;
  rc = dds_take (rd, &rawsample, &si, 1, 1);
  CU_ASSERT_EQ_FATAL (rc, 1);
  CU_ASSERT_FATAL(si.valid_data);
  CU_ASSERT_EQ_FATAL (sample.long_1, 345);
  CU_ASSERT_EQ_FATAL (sample.long_2, 678);
  CU_ASSERT_EQ_FATAL (sample.long_3, 101);
}

CU_Test (ddsc_tcp, basic)
{
  do_tcp (do_basic_write, NULL);
}

struct inject_arg {
  ddsrt_iovec_t data;
  ddsrt_iov_len_t split; /* if non-zero, number of bytes to send in the first write */
  uint32_t min_read_fd;
};

static uint32_t wait_for_tcp_log (const ddsrt_atomic_uint32_t *flag)
{
  const ddsrt_mtime_t deadline = ddsrt_mtime_add_duration (ddsrt_time_monotonic (), DDS_SECS (2));
  uint32_t value;
  while ((value = ddsrt_atomic_ld32 (flag)) == 0 && ddsrt_time_monotonic ().v < deadline.v)
    dds_sleepfor (DDS_MSECS (1));
  return value;
}

static void do_inject (dds_entity_t rd, dds_entity_t wr, void *varg)
{
  const struct inject_arg *arg = varg;
  if (arg->min_read_fd > 0)
    do_basic_write (rd, wr, NULL);

  struct ddsi_domaingv * const gvwr = get_domaingv (wr);

  // Find reader's proxy participant in writer's domain
  dds_guid_t rdguid;
  dds_get_guid (rd, &rdguid);
  ddsi_guid_t rdpp_guid = dds_guid_to_ddsi_guid (rdguid);
  rdpp_guid.entityid.u = DDSI_ENTITYID_PARTICIPANT;
  ddsi_thread_state_awake (ddsi_lookup_thread_state (), gvwr);
  struct ddsi_proxy_participant *rdproxypp = ddsi_entidx_lookup_proxy_participant_guid (gvwr->entity_index, &rdpp_guid);
  CU_ASSERT_NEQ_FATAL (rdproxypp, NULL);
  ddsi_thread_state_asleep (ddsi_lookup_thread_state ());
  // ... because we need the address
  ddsi_xlocator_t xloc;
  ddsi_addrset_any_uc (rdproxypp->as_default, &xloc);

  // Make writer's domain mute so we can inject garbage in the TCP connection without
  // interfering with RTPS messages being sent in the background
  dds_domain_set_deafmute (wr, false, true, DDS_INFINITY);

  dds_domainid_t rd_domain_id;
  CU_ASSERT_EQ_FATAL (dds_get_domainid (rd, &rd_domain_id), DDS_RETCODE_OK);
  CU_ASSERT_LT_FATAL (rd_domain_id, sizeof (blocked_read_fds) / sizeof (blocked_read_fds[0]));

  DDSI_DECL_TRAN_WRITE_MSGFRAGS_PTR(mf, 1);
  mf->niov = 1;
  mf->iov[0] = arg->data;
  if (arg->split > 0 && arg->split < arg->data.iov_len)
  {
    // Send the remainder only after the receiver has reached its TCP read wait.
    ddsrt_atomic_st32 (&blocked_read_fds[rd_domain_id], 0);
    mf->iov[0].iov_len = arg->split;
    CU_ASSERT_EQ (ddsi_conn_write (xloc.conn, &xloc.c, mf, 0, NULL), DDS_RETCODE_OK);
    const uint32_t fd_plus_one = wait_for_tcp_log (&blocked_read_fds[rd_domain_id]);
    CU_ASSERT_GT (fd_plus_one, arg->min_read_fd);
    mf->iov[0].iov_base = (char *) arg->data.iov_base + arg->split;
    mf->iov[0].iov_len = arg->data.iov_len - arg->split;
    ddsi_conn_write (xloc.conn, &xloc.c, mf, 0, NULL);
  }
  else
  {
    ddsi_conn_write (xloc.conn, &xloc.c, mf, 0, NULL);
  }

  CU_ASSERT_EQ (wait_for_tcp_log (&framing_errors), 1u << rd_domain_id);
}

static void inject_wrong_smid (ddsrt_iov_len_t split, uint32_t min_read_fd)
{
  unsigned char msg[] = {
    'R', 'T', 'P', 'S', /* version (don't care): */ 2,5,
    /* vendor id (don't care, 1.16 = Cyclone */ 1,16,
    /* GUID prefix (don't care) */ 1,16,3,4, 5,6,7,8, 9,10,11,12,
    /* SMID_ADLINK_MSG_LEN, big-endian, 4 octets-to-next-header */ 130,0,0,4,
    /* fake length */ 0x0,0x0,0x0,0x20
  };
  struct inject_arg arg = {
    .data = {
      .iov_len = sizeof (msg),
      .iov_base = msg
    },
    .split = split,
    .min_read_fd = min_read_fd
  };
  do_tcp (do_inject, &arg);
}

CU_Test (ddsc_tcp, inject_wrong_smid)
{
  inject_wrong_smid (0, 0);
}

CU_Test (ddsc_tcp, inject_split_message)
{
#if defined(DDS_HAS_TCP) && (defined(__QNXNTO__) || defined(DDS_TEST_QNX_HIGH_FD))
  // Reserve the lower descriptors so that the receiver must wait on a high socket FD.
  const int source = open ("/dev/null", O_RDONLY);
  CU_ASSERT_FATAL (source >= 0);

  int reserved[FD_SETSIZE];
  size_t n = 0;
  int fd = source;
  while (fd < FD_SETSIZE && n < sizeof (reserved) / sizeof (reserved[0]))
  {
    if ((fd = fcntl (source, F_DUPFD, 0)) < 0)
      break;
    reserved[n++] = fd;
  }
  if (fd >= FD_SETSIZE)
    inject_wrong_smid (8, FD_SETSIZE);
  while (n > 0)
    (void) close (reserved[--n]);
  (void) close (source);
  CU_ASSERT (fd >= FD_SETSIZE);
#else
  inject_wrong_smid (8, 0);
#endif
}

CU_Test (ddsc_tcp, inject_short_length)
{
  unsigned char msg[] = {
    'R', 'T', 'P', 'S', /* version (don't care): */ 2,5,
    /* vendor id (don't care, 1.16 = Cyclone */ 1,16,
    /* GUID prefix (don't care) */ 1,16,3,4, 5,6,7,8, 9,10,11,12,
    /* SMID_ADLINK_MSG_LEN, big-endian, 4 octets-to-next-header */ 129,0,0,4,
    /* fake length */ 0x0,0x0,0x0,0x3
  };
  struct inject_arg arg = {
    .data = {
      .iov_len = 28,
      .iov_base = msg
    }
  };
  do_tcp (do_inject, &arg);
}

CU_Test (ddsc_tcp, inject_oversize_length)
{
  unsigned char msg[] = {
    'R', 'T', 'P', 'S', /* version (don't care): */ 2,5,
    /* vendor id (don't care, 1.16 = Cyclone */ 1,16,
    /* GUID prefix (don't care) */ 1,16,3,4, 5,6,7,8, 9,10,11,12,
    /* SMID_ADLINK_MSG_LEN, big-endian, 4 octets-to-next-header */ 129,0,0,4,
    /* fake length */ 0x33,0x44,0x55,0x66
  };
  struct inject_arg arg = {
    .data = {
      .iov_len = 28,
      .iov_base = msg
    }
  };
  do_tcp (do_inject, &arg);
}

CU_Test (ddsc_tcp, connect_refused_then_retry)
{
  const dds_entity_t dom = dds_create_domain (0,
    "<General><Interfaces><NetworkInterface address=\"127.0.0.1\"/></Interfaces>"
    "<Transport>tcp</Transport></General>"
    "<TCP><Port>-1</Port><WriteTimeout>100 ms</WriteTimeout></TCP>");
#ifdef DDS_HAS_TCP
  CU_ASSERT_GT_FATAL (dom, 0);
  struct ddsi_domaingv * const gv = get_domaingv (dom);
  CU_ASSERT_NEQ_FATAL (gv, NULL);

  /* Reserve a loopback port without listening: the first connection is
     refused.  Then listen on the same port and retry the cached destination. */
  ddsrt_socket_t listener;
  CU_ASSERT_EQ_FATAL (ddsrt_socket (&listener, AF_INET, SOCK_STREAM, 0), DDS_RETCODE_OK);
  struct sockaddr_in addr;
  memset (&addr, 0, sizeof (addr));
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl (INADDR_LOOPBACK);
  CU_ASSERT_EQ_FATAL (ddsrt_bind (listener, (struct sockaddr *) &addr, sizeof (addr)), DDS_RETCODE_OK);
  socklen_t addrlen = sizeof (addr);
  CU_ASSERT_EQ_FATAL (ddsrt_getsockname (listener, (struct sockaddr *) &addr, &addrlen), DDS_RETCODE_OK);

  const ddsi_locator_t loc = {
    .kind = DDSI_LOCATOR_KIND_TCPv4,
    .port = ntohs (addr.sin_port),
    .address = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 127, 0, 0, 1 }
  };
  char byte = 'x';
  DDSI_DECL_TRAN_WRITE_MSGFRAGS_PTR (mf, 1);
  mf->niov = 1;
  mf->iov[0].iov_base = &byte;
  mf->iov[0].iov_len = 1;
  size_t nwritten = 0;
  CU_ASSERT_LT (ddsi_conn_write (gv->xmit_conns_data[0], &loc, mf, 0, &nwritten), 0);
  CU_ASSERT_EQ (nwritten, 0);

  CU_ASSERT_EQ_FATAL (ddsrt_listen (listener, 1), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (ddsi_conn_write (gv->xmit_conns_data[0], &loc, mf, 0, &nwritten), DDS_RETCODE_OK);
  CU_ASSERT_EQ (nwritten, 1);
  ddsrt_socket_t accepted;
  CU_ASSERT_EQ_FATAL (ddsrt_accept (listener, NULL, NULL, &accepted), DDS_RETCODE_OK);
  CU_ASSERT_EQ (dds_delete (dom), DDS_RETCODE_OK);
  ddsrt_close (accepted);
  ddsrt_close (listener);
#else
  CU_ASSERT_LT_FATAL (dom, 0);
#endif
}
