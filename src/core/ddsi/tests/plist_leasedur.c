// Copyright(c) 2019 to 2020 ZettaScale Technology and others
//
// This program and the accompanying materials are made available under the
// terms of the Eclipse Public License v. 2.0 which is available at
// http://www.eclipse.org/legal/epl-2.0, or the Eclipse Distribution License
// v. 1.0 which is available at
// http://www.eclipse.org/org/documents/edl-v10.php.
//
// SPDX-License-Identifier: EPL-2.0 OR BSD-3-Clause

#include "CUnit/Test.h"
#include "dds/version.h"
#include "dds/ddsrt/cdtors.h"
#include "dds/ddsrt/heap.h"
#include "dds/ddsrt/endian.h"
#include "dds/ddsrt/environ.h"
#include "dds/ddsi/ddsi_iid.h"
#include "dds/ddsi/ddsi_proxy_participant.h"
#include "dds/ddsi/ddsi_entity_index.h"
#include "dds/ddsi/ddsi_serdata.h"
#include "dds/ddsi/ddsi_domaingv.h"
#include "dds/ddsi/ddsi_thread.h"
#include "dds/ddsi/ddsi_init.h"
#include "ddsi__participant.h"
#include "ddsi__plist.h"
#include "ddsi__radmin.h"
#include "ddsi__xmsg.h"
#include "ddsi__vendor.h"
#include "ddsi__receive.h"
#include "ddsi__tran.h"
#include "ddsi__protocol.h"
#include "mem_ser.h"

/* We already used "liveliness" for participant lease durations in the API
   (including the built-in topics), and now dropped the "participant lease
   duration" everywhere *except* in the (de)serialisation code.

   That means the discovery (de)serializer is now aware of whether it is
   processing SPDP or SEDP data, and now needs to ignore DDSI_PI_LIVELINESS
   for SPDP and ignore DDSI_PI_PARTICIPANT_LEASE_DURATION for SEDP, because
   they both map to the liveliness QoS setting.

   - Use big-endian for convenience, that way the parameter header is:

     (id << 16) | length

   and this test isn't concerned with byte-swapping anyway

   - lease duration is seconds, fraction
   - liveliness is kind, seconds, fraction */
#define HDR(id, len) SER32BE(((uint32_t)(id) << 16) | (uint32_t)(len))
#define SENTINEL     HDR(DDSI_PID_SENTINEL, 0)
#define RLD(s, f)    SER32BE((uint32_t)s), SER32BE((uint32_t)f)
#define RLL(k, s, f) SER32BE((uint32_t)(k)), RLD(s, f)
#define LD(s, f)     HDR(DDSI_PID_PARTICIPANT_LEASE_DURATION, 8), RLD(s, f)
#define LL(k, s, f)  HDR(DDSI_PID_LIVELINESS, 12), RLL(k, s, f)

struct plist_valid {
  bool valid;
  bool present;
  dds_liveliness_kind_t kind;
  dds_duration_t lease_duration;
};
struct plist_cdr {
  struct plist_valid spdp, others;
  unsigned char cdr[44];
};
static const struct plist_cdr plists[] = {
  { .spdp = { true, true, DDS_LIVELINESS_AUTOMATIC, 3071111111 },
    .others = { true, false, (dds_liveliness_kind_t)0, 0 },
    .cdr = { LD(3,0x12345679), SENTINEL } },
  { .spdp = { true, false, (dds_liveliness_kind_t)0, 0 },
    .others = { true, true, DDS_LIVELINESS_MANUAL_BY_PARTICIPANT, 2041944443 },
    .cdr = { LL(1, 2,0x0abcdefb), SENTINEL } },
  { .spdp = { true, true, DDS_LIVELINESS_AUTOMATIC, 3071111111 },
    .others = { true, true, DDS_LIVELINESS_MANUAL_BY_PARTICIPANT, 2041944443 },
    .cdr = { LD(3,0x12345679), LL(1, 2,0x0abcdefb), SENTINEL } },
  { .spdp = { true, true, DDS_LIVELINESS_AUTOMATIC, 3071111111 },
    .others = { true, true, DDS_LIVELINESS_MANUAL_BY_PARTICIPANT, 2041944443 },
    .cdr = { LL(1, 2,0x0abcdefb), LD(3,0x12345679), SENTINEL } },
  { // invalid for SPDP because there are two copies of lease duration,
    // SEDP ignores those and so accepts it
    .spdp = { false, false, (dds_liveliness_kind_t)0, 0 },
    .others = { true,  false, (dds_liveliness_kind_t)0, 0 },
    .cdr = { LD(3,0x12345679), LD(4,0x12345679), SENTINEL } },
  { // invalid for SEDP because there are two copies of liveliness,
    // SPDP ignores those and so accepts it
    .spdp = { true, false, (dds_liveliness_kind_t)0, 0 },
    .others = { false, false, (dds_liveliness_kind_t)0, 0 },
    .cdr = { LL(1, 2,0x0abcdefb), LL(1, 5,0x0abcdefb), SENTINEL } },
};

// context table order must match use in plists[i].valid
static const enum ddsi_plist_context_kind contexts[] = {
  DDSI_PLIST_CONTEXT_PARTICIPANT,
  DDSI_PLIST_CONTEXT_ENDPOINT,
  DDSI_PLIST_CONTEXT_TOPIC,
  DDSI_PLIST_CONTEXT_INLINE_QOS
};

static struct ddsi_cfgst *cfgst;
static struct ddsi_domaingv gv;
static struct ddsi_rbufpool *rbufpool;

static void setup (void)
{
  ddsrt_init ();
  ddsi_iid_init ();
  ddsi_thread_states_init ();
  const char *config = "";
  (void) ddsrt_getenv ("CYCLONEDDS_URI", &config);
  cfgst = ddsi_config_init (config, &gv.config, 0);
  assert (cfgst != NULL);
  ddsi_config_domain_init (&gv, cfgst);
  rbufpool = ddsi_rbufpool_new (&gv.logconfig, 131072, 65536);
  ddsi_init (&gv, NULL);
}

static void teardown (void)
{
  ddsi_fini (&gv);
  ddsi_rbufpool_free (rbufpool);
  ddsi_config_domain_fini (&gv, cfgst);
  ddsi_iid_fini ();
  ddsi_thread_states_fini ();
  ddsrt_fini ();
}

CU_Test (ddsi_plist_leasedur, deser, .init = setup, .fini = teardown)
{
  for (size_t j = 0; j < sizeof (contexts) / sizeof (contexts[0]); j++)
  {
    for (size_t i = 0; i < sizeof (plists) / sizeof (plists[0]); i++)
    {
      ddsi_plist_src_t src = {
        .protocol_version = {2, 1},
        .vendorid = DDSI_VENDORID_ECLIPSE,
        .encoding = DDSI_RTPS_PL_CDR_BE,
        .buf = plists[i].cdr,
        .bufsz = sizeof (plists[i].cdr),
        .strict = true
      };
      ddsi_plist_t plist;
      dds_return_t ret;

      struct plist_valid const * const exp =
        (contexts[j] == DDSI_PLIST_CONTEXT_PARTICIPANT) ? &plists[i].spdp : &plists[i].others;
      ret = ddsi_plist_init_frommsg (&plist, NULL, ~(uint64_t)0, ~(uint64_t)0, &src, &gv, contexts[j]);
      CU_ASSERT_NEQ_FATAL ((ret == 0) == exp->valid, 0);
      if (exp->valid)
      {
        CU_ASSERT_FATAL (plist.present == 0 && plist.aliased == 0);
        CU_ASSERT_FATAL (((plist.qos.present & DDSI_QP_LIVELINESS) != 0) == exp->present);
        CU_ASSERT_EQ_FATAL (plist.qos.aliased, 0);
        if (exp->present)
        {
          CU_ASSERT_EQ_FATAL (plist.qos.liveliness.kind, exp->kind);
          CU_ASSERT_EQ_FATAL (plist.qos.liveliness.lease_duration, exp->lease_duration);
        }
        ddsi_plist_fini (&plist);
      }
    }
  }
}

CU_Test (ddsi_plist_leasedur, ser_spdp, .init = setup, .fini = teardown)
{
  ddsi_guid_t guid;
  memset (&guid, 0, sizeof (guid));
  struct ddsi_xmsg *m = ddsi_xmsg_new (gv.xmsgpool, &guid, NULL, 64, DDSI_XMSG_KIND_DATA);
  CU_ASSERT_NEQ_FATAL (m, NULL);
  struct ddsi_xmsg_marker marker;
  void *x = ddsi_xmsg_append (m, &marker, 0);
  (void) x;

  ddsi_plist_t plist;
  ddsi_plist_init_empty (&plist);
  plist.qos.present |= DDSI_QP_LIVELINESS;
  plist.qos.liveliness.kind = DDS_LIVELINESS_AUTOMATIC;
  plist.qos.liveliness.lease_duration = 3071111111;
  ddsi_plist_addtomsg_bo (m, &plist, 0, DDSI_QP_LIVELINESS, DDSRT_BOSEL_BE, DDSI_PLIST_CONTEXT_PARTICIPANT);
  ddsi_xmsg_addpar_sentinel_bo (m, DDSRT_BOSEL_BE);

  const uint8_t expected[] = { LD(3,0x12345679), SENTINEL };
  const unsigned char *cdr = ddsi_xmsg_submsg_from_marker (m, marker);
  CU_ASSERT_MEMEQ (expected, sizeof (expected), cdr, sizeof (expected));

  ddsi_plist_fini (&plist);
  ddsi_xmsg_free (m);
}

CU_Test (ddsi_plist_leasedur, ser_others, .init = setup, .fini = teardown)
{
  for (size_t j = 0; j < sizeof (contexts) / sizeof (contexts[0]); j++)
  {
    // SPDP is handled separately
    if (contexts[j] == DDSI_PLIST_CONTEXT_PARTICIPANT)
      continue;

    ddsi_guid_t guid;
    memset (&guid, 0, sizeof (guid));
    struct ddsi_xmsg *m = ddsi_xmsg_new (gv.xmsgpool, &guid, NULL, 64, DDSI_XMSG_KIND_DATA);
    CU_ASSERT_NEQ_FATAL (m, NULL);
    struct ddsi_xmsg_marker marker;
    void *x = ddsi_xmsg_append (m, &marker, 0);
    (void) x;

    ddsi_plist_t plist;
    ddsi_plist_init_empty (&plist);
    plist.qos.present |= DDSI_QP_LIVELINESS;
    plist.qos.liveliness.kind = DDS_LIVELINESS_MANUAL_BY_PARTICIPANT;
    plist.qos.liveliness.lease_duration = 2041944443;
    ddsi_plist_addtomsg_bo (m, &plist, 0, DDSI_QP_LIVELINESS, DDSRT_BOSEL_BE, DDSI_PLIST_CONTEXT_ENDPOINT);
    ddsi_xmsg_addpar_sentinel_bo (m, DDSRT_BOSEL_BE);

    const uint8_t expected[] = { LL(1, 2,0x0abcdefb), SENTINEL };
    const unsigned char *cdr = ddsi_xmsg_submsg_from_marker (m, marker);
    CU_ASSERT_MEMEQ (expected, sizeof (expected), cdr, sizeof (expected));

    ddsi_plist_fini (&plist);
    ddsi_xmsg_free (m);
  }
}

#define UDPLOCATOR(a,b,c,d,port) \
  SER32BE (DDSI_LOCATOR_KIND_UDPv4), \
  SER32BE(port), \
  SER32BE(0),SER32BE(0),SER32BE(0), \
  (a),(b),(c),(d)

#define TEST_GUIDPREFIX_BYTES(use_correct_prefix) (use_correct_prefix ? 7 : 8),7,3,4, 5,6,7,8, 9,10,11,12

struct logger_arg {
  ddsrt_atomic_uint32_t match;
};

static struct logger_arg logger_arg = {
  DDSRT_ATOMIC_UINT32_INIT (0)
};

static void logger (void *ptr, const dds_log_data_t *data)
{
  struct logger_arg *arg = ptr;
  printf ("%s", data->message);
  fflush (stdout);
  if (strstr (data->message, "mismatch with RTPS source"))
    ddsrt_atomic_or32 (&arg->match, 1);
}

static void setup_and_start (void)
{
  setup ();
  dds_set_log_sink (&logger, &logger_arg);
  dds_set_trace_sink (&logger, &logger_arg);
  // not very proper to do this here
  dds_log_cfg_init (&gv.logconfig, gv.config.domainId, DDS_LC_TRACE, stderr, NULL);

  ddsi_set_deafmute (&gv, true, true, DDS_INFINITY);
  ddsi_start (&gv);
  // Register the main thread, then claim it as spawned by Cyclone because the
  // internal processing has various asserts that it isn't an application thread
  // doing the dirty work
  struct ddsi_thread_state * const thrst = ddsi_lookup_thread_state ();
  assert (thrst->state == DDSI_THREAD_STATE_LAZILY_CREATED);
  thrst->state = DDSI_THREAD_STATE_ALIVE;
  ddsrt_atomic_stvoidp (&thrst->gv, &gv);
  ddsrt_atomic_st32 (&logger_arg.match, 0);
}

static void stop_and_teardown (void)
{
  dds_set_log_sink (0, 0);
  dds_set_trace_sink (0, 0);

  // Shutdown currently relies on sending packets to shutdown receiver threads
  // handling individual sockets (this sometime causes issues with firewalls, too)
  ddsi_set_deafmute (&gv, false, false, DDS_INFINITY);
  // On shutdown there is an expectation that the thread was discovered dynamically.
  // We overrode it in the setup code, we undo it now.
  struct ddsi_thread_state * const thrst = ddsi_lookup_thread_state ();
  thrst->state = DDSI_THREAD_STATE_LAZILY_CREATED;
  ddsi_stop (&gv);
  teardown ();
}

// NOLINTNEXTLINE(clang-analyzer-optin.performance.Padding) - keep the test cases in vendor, SPDP, SEDP order
struct reader_discovery_case {
  uint8_t vendor_minor;
  int version_flags; /* -1 omits the participant version information */
  int kind; /* -1 omits the reader type consistency policy */
  bool force_type_validation;
  bool expect_allow;
};

static const struct reader_discovery_case legacy_reader = { DDSI_VENDORID_MINOR_ECLIPSE, -1, -1, false, true };

static void ddsi_plist_leasedur_new_proxypp_impl (bool include_lease_duration, bool use_correct_prefix, const struct reader_discovery_case *tc)
{
  struct ddsi_thread_state * const thrst = ddsi_lookup_thread_state ();
  const uint32_t rport = gv.loc_meta_uc.port;
  const uint32_t xport = 1 + (gv.intf_xlocators[0].c.port % 65535);

  // not static nor const: we need to patch in the port number
  unsigned char pkt_header[] = {
    'R', 'T', 'P', 'S', gv.config.protocol_version.major, gv.config.protocol_version.minor,
    // vendor id: major 1 is a given
    1, tc->vendor_minor,
    // GUID prefix: first two bytes ordinarily have vendor id, so 7,7 is
    // guaranteed to not be used locally
    TEST_GUIDPREFIX_BYTES (true),
    // DATA: flags (4 = dataflag + big-endian); octets-to-next-header = 0
    // means it continues until the end
    DDSI_RTPS_SMID_DATA, 4, 0,0,
    0,0, // extra flags
    0,16, // octets to inline QoS (no inline qos here, so: to payload)
    SER32BE (DDSI_ENTITYID_UNKNOWN),
    SER32BE (DDSI_ENTITYID_SPDP_BUILTIN_PARTICIPANT_WRITER),
    SER32BE (0), SER32BE (1), // seq number 1
    0,2, // PL_CDR_BE
    0,0, // options = 0
    HDR (DDSI_PID_PARTICIPANT_GUID, 16),
      TEST_GUIDPREFIX_BYTES (use_correct_prefix), SER32BE (DDSI_ENTITYID_PARTICIPANT),
    HDR (DDSI_PID_BUILTIN_ENDPOINT_SET, 4),         SER32BE (DDSI_DISC_BUILTIN_ENDPOINT_SUBSCRIPTION_ANNOUNCER),
    HDR (DDSI_PID_PROTOCOL_VERSION, 4),             gv.config.protocol_version.major, gv.config.protocol_version.minor, 0,0,
    HDR (DDSI_PID_VENDORID, 4),                     1, tc->vendor_minor, 0,0,
    HDR (DDSI_PID_DEFAULT_UNICAST_LOCATOR, 24),     UDPLOCATOR (127,0,0,1, rport),
    HDR (DDSI_PID_METATRAFFIC_UNICAST_LOCATOR, 24), UDPLOCATOR (127,0,0,1, rport)
  };
  unsigned char pkt_leasedur[] = {
    HDR (DDSI_PID_PARTICIPANT_LEASE_DURATION, 8),   SER32BE (3), SER32BE (0x12345679),
  };
  const unsigned char pkt_version_info[] = {
    HDR (DDSI_PID_CYCLONE_VERSION_INFO, 28),
    SER32BE (0), SER32BE ((uint32_t) tc->version_flags), SER32BE (0), SER32BE (0), SER32BE (0),
    SER32BE (1), 0,0,0,0 /* empty internals string */
  };
  unsigned char pkt_trailer[] = {
    SENTINEL
  };
  struct ddsi_network_packet_info pktinfo;
  ddsi_conn_locator (gv.xmit_conns_meta[0], &pktinfo.src);
  pktinfo.src.port = xport;
  pktinfo.dst.kind = DDSI_LOCATOR_KIND_INVALID;
  pktinfo.if_index = 0;
  const ddsi_guid_t proxypp_guid = {
    .prefix = ddsi_ntoh_guid_prefix ((ddsi_guid_prefix_t){ .s = { TEST_GUIDPREFIX_BYTES (use_correct_prefix) } }),
    .entityid = { .u = DDSI_ENTITYID_PARTICIPANT }
  };

  // Process the packet we so carefully constructed above as if it was received
  // over the network.  Stack is deaf (and mute), so there is no risk that the
  // message gets dropped because some buffer is full
  struct ddsi_rmsg *rmsg = ddsi_rmsg_new (rbufpool);
  unsigned char *buf = (unsigned char *) DDSI_RMSG_PAYLOAD (rmsg);
  size_t size = 0;
  memcpy (buf, pkt_header, sizeof (pkt_header));
  size += sizeof (pkt_header);
  if (include_lease_duration)
  {
    memcpy (buf + size, pkt_leasedur, sizeof (pkt_leasedur));
    size += sizeof (pkt_leasedur);
  }
  if (tc->version_flags >= 0)
  {
    memcpy (buf + size, pkt_version_info, sizeof (pkt_version_info));
    size += sizeof (pkt_version_info);
  }
  memcpy (buf + size, pkt_trailer, sizeof (pkt_trailer));
  size += sizeof (pkt_trailer);
  ddsi_rmsg_setsize (rmsg, (uint32_t) size);
  ddsi_handle_rtps_message (thrst, &gv, gv.data_conn_uc[0], NULL, rbufpool, rmsg, size, &pktinfo);
  ddsi_rmsg_commit (rmsg);

  // Discovery data processing is done by the dq.builtin thread, so we can't be
  // sure the SPDP message gets processed immediately.  Polling seems reasonable
  const dds_time_t tend = dds_time () + DDS_SECS (10);
  struct ddsi_proxy_participant *proxypp = NULL;
  ddsi_thread_state_awake (thrst, &gv);
  while ((proxypp == NULL && ddsrt_atomic_ld32 (&logger_arg.match) == 0) && dds_time () < tend)
  {
    ddsi_thread_state_asleep (thrst);
    dds_sleepfor (DDS_MSECS (10));
    ddsi_thread_state_awake (thrst, &gv);
    proxypp = ddsi_entidx_lookup_proxy_participant_guid (gv.entity_index, &proxypp_guid);
  }

  // After waiting for a reasonable amount of time, the (fake) proxy participant
  // should exist and have picked up the lease duration from the message, unless
  // we introduced a mismatch between the source prefix and the GUID in the
  // discovery data
  if (!use_correct_prefix)
  {
    CU_ASSERT_EQ_FATAL (proxypp, NULL);
    CU_ASSERT_NEQ_FATAL (ddsrt_atomic_ld32 (&logger_arg.match), 0);
  }
  else
  {
    CU_ASSERT_NEQ_FATAL (proxypp, NULL);
    CU_ASSERT_NEQ_FATAL (proxypp->plist->qos.present & DDSI_QP_LIVELINESS, 0);
    CU_ASSERT_EQ_FATAL (proxypp->plist->qos.liveliness.kind, DDS_LIVELINESS_AUTOMATIC);
    if (include_lease_duration) {
      CU_ASSERT_EQ_FATAL (proxypp->plist->qos.liveliness.lease_duration, 3071111111);
    } else {
      CU_ASSERT_EQ_FATAL (proxypp->plist->qos.liveliness.lease_duration, DDS_SECS (100));
    }
    CU_ASSERT_EQ_FATAL (proxypp->lease->tdur, proxypp->plist->qos.liveliness.lease_duration);
  }
  ddsi_thread_state_asleep (thrst);
}

CU_Test (ddsi_plist_leasedur, new_proxypp, .init = setup_and_start, .fini = stop_and_teardown)
{
  ddsi_plist_leasedur_new_proxypp_impl (true, true, &legacy_reader);
}

CU_Test (ddsi_plist_leasedur, new_proxypp_wrong_prefix, .init = setup_and_start, .fini = stop_and_teardown)
{
  ddsi_plist_leasedur_new_proxypp_impl (true, false, &legacy_reader);
}

CU_Test (ddsi_plist_leasedur, new_proxypp_def, .init = setup_and_start, .fini = stop_and_teardown)
{
  ddsi_plist_leasedur_new_proxypp_impl (false, true, &legacy_reader);
}

static ddsi_guid_t create_local_participant (void)
{
  struct ddsi_thread_state * const thrst = ddsi_lookup_thread_state ();
  ddsi_guid_t ppguid;
  ddsi_plist_t plist;
  ddsi_plist_init_empty (&plist);
  plist.qos.present |= DDSI_QP_LIVELINESS;
  plist.qos.liveliness.kind = DDS_LIVELINESS_AUTOMATIC;
  plist.qos.liveliness.lease_duration = DDS_SECS (10);
  ddsi_thread_state_awake (thrst, &gv);
  ddsi_generate_participant_guid (&ppguid, &gv);
  dds_return_t ret = ddsi_new_participant (&ppguid, &gv, 0, &plist);
  ddsi_thread_state_asleep (thrst);
  CU_ASSERT_GEQ_FATAL (ret, 0);
  ddsi_plist_fini (&plist);
  return ppguid;
}

CU_Test (ddsi_plist, spdp_type_consistency_default, .init = setup_and_start, .fini = stop_and_teardown)
{
  const ddsi_guid_t guid = create_local_participant ();
  struct ddsi_thread_state * const thrst = ddsi_lookup_thread_state ();
  ddsi_thread_state_awake (thrst, &gv);
  struct ddsi_participant *pp = ddsi_entidx_lookup_participant_guid (gv.entity_index, &guid);
  CU_ASSERT_NEQ_FATAL (pp, NULL);
  ddsi_plist_t plist;
  ddsrt_mutex_lock (&pp->e.lock);
  const bool decoded = pp->spdp_serdata && ddsi_serdata_to_sample (pp->spdp_serdata, &plist, NULL, NULL);
  ddsrt_mutex_unlock (&pp->e.lock);
  ddsi_thread_state_asleep (thrst);
  CU_ASSERT_FATAL (decoded);
  CU_ASSERT ((plist.present & PP_CYCLONE_VERSION_INFO) &&
             (plist.cyclone_version_info.flags & DDSI_CYCLONE_FL_DISCOVERY_TCE_DISALLOW));
  ddsi_plist_fini (&plist);
}

CU_Test (ddsi_plist, spdp_version_info, .init = setup_and_start, .fini = stop_and_teardown)
{
  const ddsi_guid_t guid = create_local_participant ();
  struct ddsi_thread_state * const thrst = ddsi_lookup_thread_state ();
  ddsi_thread_state_awake (thrst, &gv);
  struct ddsi_participant *pp = ddsi_entidx_lookup_participant_guid (gv.entity_index, &guid);
  CU_ASSERT_NEQ_FATAL (pp, NULL);
  ddsi_plist_t plist;
  ddsrt_mutex_lock (&pp->e.lock);
  const bool decoded = pp->spdp_serdata && ddsi_serdata_to_sample (pp->spdp_serdata, &plist, NULL, NULL);
  ddsrt_mutex_unlock (&pp->e.lock);
  ddsi_thread_state_asleep (thrst);
  CU_ASSERT_FATAL (decoded);
  CU_ASSERT_FATAL (plist.present & PP_CYCLONE_VERSION_INFO);
  ddsi_cyclone_version_info_t exp;
  ddsi_cyclone_version_info_set_version (&exp, DDS_VERSION_MAJOR, DDS_VERSION_MINOR, DDS_VERSION_PATCH, DDS_GIT_HASH);
  const ddsi_cyclone_version_info_t *vi = &plist.cyclone_version_info;
  CU_ASSERT_EQ (vi->major, DDS_VERSION_MAJOR);
  CU_ASSERT_EQ (vi->minor, DDS_VERSION_MINOR);
  CU_ASSERT_EQ (vi->patch, DDS_VERSION_PATCH);
  CU_ASSERT_EQ (vi->revision, 0);
  CU_ASSERT_EQ (memcmp (vi->commit, exp.commit, sizeof (vi->commit)), 0);
  ddsi_plist_fini (&plist);
}

static void ddsi_plist_leasedur_new_proxyrd_impl (bool include_lease_duration, bool use_correct_prefix, const struct reader_discovery_case *tc)
{
  struct ddsi_thread_state * const thrst = ddsi_lookup_thread_state ();
  ddsi_plist_leasedur_new_proxypp_impl (false, true, tc);
  CU_ASSERT_EQ_FATAL (ddsrt_atomic_ld32 (&logger_arg.match), 0);
  const ddsi_guid_t ppguid = create_local_participant ();

  // not static nor const: we need to patch in the port number
  const unsigned char pkt_p0[] = {
    'R', 'T', 'P', 'S', gv.config.protocol_version.major, gv.config.protocol_version.minor,
    // vendor id: major 1 is a given
    1, tc->vendor_minor,
    // GUID prefix: first two bytes ordinarily have vendor id, so 7,7 is
    // guaranteed to not be used locally
    TEST_GUIDPREFIX_BYTES (true),
    // INFO_DST: flags (0 = big-endian); octets-to-next-header = 12
    DDSI_RTPS_SMID_INFO_DST, 0, 0,12
    // guid prefix of local node (= ppguidprefix_base) comes here
  };
  const unsigned char pkt_p1[] = {
    // HEARTBEAT; flags (2 = final+big-endian); octets-to-next-header = 28
    DDSI_RTPS_SMID_HEARTBEAT, 2, 0,28,
    SER32BE (DDSI_ENTITYID_SEDP_BUILTIN_SUBSCRIPTIONS_READER),
    SER32BE (DDSI_ENTITYID_SEDP_BUILTIN_SUBSCRIPTIONS_WRITER),
    SER32BE (0), SER32BE (1), // min seq number 1 \_ empty WHC
    SER32BE (0), SER32BE (0), // max seq number 0 /
    SER32BE (1) // count
  };
  const unsigned char pkt_p2[] = {
    // DATA: flags (4 = dataflag + big-endian); octets-to-next-header = 0
    // means it continues until the end
    DDSI_RTPS_SMID_DATA, 4, 0,0,
    0,0, // extra flags
    0,16, // octets to inline QoS (no inline qos here, so: to payload)
    SER32BE (DDSI_ENTITYID_UNKNOWN),
    SER32BE (DDSI_ENTITYID_SEDP_BUILTIN_SUBSCRIPTIONS_WRITER),
    SER32BE (0), SER32BE (1), // seq number 1
    0,2, // PL_CDR_BE
    0,0, // options = 0
    HDR (DDSI_PID_ENDPOINT_GUID, 16),
      TEST_GUIDPREFIX_BYTES (use_correct_prefix), SER32BE (0x107), // reader-with-key
    HDR (DDSI_PID_TOPIC_NAME, 12), SER32BE (6), 't','o','p','i','c',0, 0,0,
    HDR (DDSI_PID_TYPE_NAME, 12),  SER32BE (5), 't','y','p','e',0,   0,0,0,
  };
  unsigned char pkt_p3[] = {
    HDR (DDSI_PID_LIVELINESS, 12),
      SER32BE (DDS_LIVELINESS_MANUAL_BY_PARTICIPANT),
      SER32BE (2), SER32BE (0x0abcdefb),
  };
  unsigned char pkt_p4[] = {
    SENTINEL
  };
  const unsigned char pkt_type_consistency[] = {
    HDR (DDSI_PID_TYPE_CONSISTENCY_ENFORCEMENT, 8),
    SER16BE (tc->kind),
    1, 1, 0, 0, SER8 (tc->force_type_validation), 0
  };
  struct ddsi_network_packet_info pktinfo;
  ddsi_conn_locator (gv.xmit_conns_meta[0], &pktinfo.src);
  pktinfo.dst.kind = DDSI_LOCATOR_KIND_INVALID;
  pktinfo.if_index = 0;
  const ddsi_guid_t prd_guid = {
    .prefix = ddsi_ntoh_guid_prefix ((ddsi_guid_prefix_t){ .s = { TEST_GUIDPREFIX_BYTES (use_correct_prefix) } }),
    .entityid = { .u = 0x107 }
  };

  // Process the packet we so carefully constructed above as if it was received
  // over the network.  Stack is deaf (and mute), so there is no risk that the
  // message gets dropped because some buffer is full
  struct ddsi_rmsg *rmsg = ddsi_rmsg_new (rbufpool);
  unsigned char *buf = (unsigned char *) DDSI_RMSG_PAYLOAD (rmsg);
  size_t size = 0;
  memcpy (buf + size, pkt_p0, sizeof (pkt_p0));
  size += sizeof (pkt_p0);
  ddsi_guid_prefix_t ppguidprefix = ddsi_hton_guid_prefix (ppguid.prefix);
  memcpy (buf + size, &ppguidprefix, sizeof (ppguidprefix));
  size += sizeof (ppguidprefix);
  memcpy (buf + size, pkt_p1, sizeof (pkt_p1));
  size += sizeof (pkt_p1);
  memcpy (buf + size, pkt_p2, sizeof (pkt_p2));
  size += sizeof (pkt_p2);
  if (include_lease_duration)
  {
    memcpy (buf + size, pkt_p3, sizeof (pkt_p3));
    size += sizeof (pkt_p3);
  }
  if (tc->kind >= 0)
  {
    memcpy (buf + size, pkt_type_consistency, sizeof (pkt_type_consistency));
    size += sizeof (pkt_type_consistency);
  }
  memcpy (buf + size, pkt_p4, sizeof (pkt_p4));
  size += sizeof (pkt_p4);
  ddsi_rmsg_setsize (rmsg, (uint32_t) size);
  ddsi_handle_rtps_message (thrst, &gv, gv.data_conn_uc[0], NULL, rbufpool, rmsg, size, &pktinfo);
  ddsi_rmsg_commit (rmsg);

  // Discovery data processing is done by the dq.builtin thread, so we can't be
  // sure the SEDP message gets processed immediately.  Polling seems reasonable
  const dds_time_t tend = dds_time () + DDS_SECS (10);
  struct ddsi_proxy_reader *prd = NULL;
  ddsi_thread_state_awake (thrst, &gv);
  while ((prd == NULL && ddsrt_atomic_ld32 (&logger_arg.match) == 0) && dds_time () < tend)
  {
    ddsi_thread_state_asleep (thrst);
    dds_sleepfor (DDS_MSECS (10));
    ddsi_thread_state_awake (thrst, &gv);
    prd = ddsi_entidx_lookup_proxy_reader_guid (gv.entity_index, &prd_guid);
  }

  // After waiting for a reasonable amount of time, the (fake) proxy participant
  // should exist and have picked up the lease duration from the message, unless
  // we introduced a mismatch between the source prefix and the GUID in the
  // discovery data
  if (!use_correct_prefix)
  {
    CU_ASSERT_EQ_FATAL (prd, NULL);
    CU_ASSERT_NEQ_FATAL (ddsrt_atomic_ld32 (&logger_arg.match), 0);
  }
  else
  {
    CU_ASSERT_NEQ_FATAL (prd, NULL);
    CU_ASSERT_NEQ_FATAL (prd->c.xqos->present & DDSI_QP_LIVELINESS, 0);
    if (include_lease_duration) {
      CU_ASSERT_EQ (prd->c.xqos->liveliness.kind, DDS_LIVELINESS_MANUAL_BY_PARTICIPANT);
      CU_ASSERT_EQ (prd->c.xqos->liveliness.lease_duration, 2041944443);
    } else {
      CU_ASSERT_EQ (prd->c.xqos->liveliness.kind, DDS_LIVELINESS_AUTOMATIC);
      CU_ASSERT_EQ (prd->c.xqos->liveliness.lease_duration, DDS_INFINITY);
    }
    const dds_type_consistency_enforcement_qospolicy_t *tce = &prd->c.xqos->type_consistency;
    CU_ASSERT_NEQ_FATAL (prd->c.xqos->present & DDSI_QP_TYPE_CONSISTENCY_ENFORCEMENT, 0);
    CU_ASSERT_EQ (tce->kind, tc->expect_allow ? DDS_TYPE_CONSISTENCY_ALLOW_TYPE_COERCION : DDS_TYPE_CONSISTENCY_DISALLOW_TYPE_COERCION);
    CU_ASSERT_EQ (tce->ignore_sequence_bounds, tc->expect_allow);
    CU_ASSERT_EQ (tce->ignore_string_bounds, tc->expect_allow);
    CU_ASSERT_EQ (tce->ignore_member_names, false);
    CU_ASSERT_EQ (tce->prevent_type_widening, !tc->expect_allow);
    CU_ASSERT_EQ (tce->force_type_validation, tc->force_type_validation);
  }
  ddsi_thread_state_asleep (thrst);
}

CU_Test (ddsi_plist_leasedur, new_proxyrd, .init = setup_and_start, .fini = stop_and_teardown)
{
  ddsi_plist_leasedur_new_proxyrd_impl (true, true, &legacy_reader);
}

CU_Test (ddsi_plist_leasedur, new_proxyrd_wrong_prefix, .init = setup_and_start, .fini = stop_and_teardown)
{
  ddsi_plist_leasedur_new_proxyrd_impl (true, false, &legacy_reader);
}

CU_Test (ddsi_plist_leasedur, new_proxyrd_def, .init = setup_and_start, .fini = stop_and_teardown)
{
  ddsi_plist_leasedur_new_proxyrd_impl (false, true, &legacy_reader);
}

CU_Test (ddsi_plist, type_consistency_discovery)
{
  const int current = DDSI_CYCLONE_FL_DISCOVERY_TCE_DISALLOW;
  const int allow = DDS_TYPE_CONSISTENCY_ALLOW_TYPE_COERCION, disallow = DDS_TYPE_CONSISTENCY_DISALLOW_TYPE_COERCION;
  const struct reader_discovery_case cases[] = {
    legacy_reader,
    { DDSI_VENDORID_MINOR_ECLIPSE, 0, -1, false, true },
    { DDSI_VENDORID_MINOR_ECLIPSE, 1 << 2, -1, false, true }, /* a flag older versions set */
    { DDSI_VENDORID_MINOR_ECLIPSE, current, -1, false, false },
    { DDSI_VENDORID_MINOR_ADLINK_LITE, 0, -1, false, false },
    { DDSI_VENDORID_MINOR_RTI, -1, -1, false, false },
    { DDSI_VENDORID_MINOR_ECLIPSE, 0, disallow, false, false },
    { DDSI_VENDORID_MINOR_ECLIPSE, 0, disallow, true, false },
    { DDSI_VENDORID_MINOR_ECLIPSE, current, allow, false, true },
    { DDSI_VENDORID_MINOR_ECLIPSE, current, allow, true, true }
  };
  for (size_t i = 0; i < sizeof (cases) / sizeof (cases[0]); i++)
  {
    /* Each case uses the same GUIDs and sequence numbers. */
    setup_and_start ();
    ddsi_plist_leasedur_new_proxyrd_impl (false, true, &cases[i]);
    stop_and_teardown ();
  }
}
