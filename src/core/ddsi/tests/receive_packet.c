// Copyright(c) 2025 ZettaScale Technology and others
//
// This program and the accompanying materials are made available under the
// terms of the Eclipse Public License v. 2.0 which is available at
// http://www.eclipse.org/legal/epl-2.0, or the Eclipse Distribution License
// v. 1.0 which is available at
// http://www.eclipse.org/org/documents/edl-v10.php.
//
// SPDX-License-Identifier: EPL-2.0 OR BSD-3-Clause

#include "CUnit/Theory.h"
#include "dds/ddsrt/cdtors.h"
#include "dds/ddsrt/heap.h"
#include "dds/ddsrt/endian.h"
#include "dds/ddsrt/environ.h"
#include "dds/ddsrt/sync.h"
#include "dds/ddsi/ddsi_iid.h"
#include "dds/ddsi/ddsi_proxy_participant.h"
#include "dds/ddsi/ddsi_entity_index.h"
#include "dds/ddsi/ddsi_domaingv.h"
#include "dds/ddsi/ddsi_thread.h"
#include "dds/ddsi/ddsi_init.h"
#include "dds/ddsi/ddsi_plist.h"
#include "dds/ddsi/ddsi_serdata.h"
#include "dds/ddsi/ddsi_rhc.h"
#include "dds/ddsc/dds_data_type_properties.h"
#include "ddsi__addrset.h"
#include "ddsi__participant.h"
#include "ddsi__proxy_participant.h"
#include "ddsi__endpoint.h"
#include "ddsi__proxy_endpoint.h"
#include "ddsi__plist.h"
#include "ddsi__radmin.h"
#include "ddsi__xmsg.h"
#include "ddsi__vendor.h"
#include "ddsi__receive.h"
#include "ddsi__tran.h"
#include "ddsi__protocol.h"
#include "ddsi__radmin.h"
#include "ddsi__wraddrset.h"
#include "ddsi__vnet.h"
#include "mem_ser.h"

static struct ddsi_cfgst *cfgst;
static struct ddsi_domaingv gv;
static struct ddsi_rbufpool *rbufpool;

struct logger_arg {
  ddsrt_atomic_uint32_t match;
};

static struct logger_arg logger_arg = {
  DDSRT_ATOMIC_UINT32_INIT (0)
};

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
  // with just one receive thread we don't need to send anything during shutdown and can remain deaf/mute
  gv.config.multiple_recv_threads = false;
  ddsi_init (&gv, NULL);
  rbufpool = ddsi_rbufpool_new (&gv.logconfig, 131072, 65536);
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

static void logger (void *ptr, const dds_log_data_t *data)
{
  struct logger_arg *arg = ptr;
  printf ("%s", data->message);
  fflush (stdout);
  // We know the GUID; 707 is simply how the beginnning of
  // TEST_GUIDPREFIX_BYTES gets printed, and as the first
  // two bytes are vendor code and not Cyclone DDS, this
  // suffices
  if (strstr (data->message, "malformed"))
    ddsrt_atomic_or32 (&arg->match, 1);
}

static void setup_and_start (void)
{
  setup ();
  dds_set_log_sink (&logger, &logger_arg);
  dds_set_trace_sink (&logger, &logger_arg);
  // not very proper to do this here
  // abusing DDS_LC_CONTENT a bit
  dds_log_cfg_init (&gv.logconfig, gv.config.domainId, DDS_LC_CONTENT | DDS_LC_ALL /* DDS_LC_ALL or DDS_LC_CONTENT */, stdout, stdout);

  ddsi_set_deafmute (&gv, true, true, DDS_INFINITY);
  ddsi_start (&gv);
  // Register the main thread, then claim it as spawned by Cyclone because the
  // internal processing has various asserts that it isn't an application thread
  // doing the dirty work
  struct ddsi_thread_state * const thrst = ddsi_lookup_thread_state ();
  assert (thrst->state == DDSI_THREAD_STATE_LAZILY_CREATED);
  thrst->state = DDSI_THREAD_STATE_ALIVE;
  ddsrt_atomic_stvoidp (&thrst->gv, &gv);
}

static void stop_and_teardown (void)
{
  dds_set_log_sink (0, 0);
  dds_set_trace_sink (0, 0);

  // On shutdown there is an expectation that the thread was discovered dynamically.
  // We overrode it in the setup code, we undo it now.
  struct ddsi_thread_state * const thrst = ddsi_lookup_thread_state ();
  thrst->state = DDSI_THREAD_STATE_LAZILY_CREATED;
  ddsi_stop (&gv);
  teardown ();
}

struct serdata {
  struct ddsi_serdata c;
  uint32_t size;
};

static void serdata_free (struct ddsi_serdata *sd) {
  ddsrt_free (sd);
}

static struct ddsi_serdata *serdata_from_ser (const struct ddsi_sertype *st, enum ddsi_serdata_kind kind, const struct ddsi_rdata *fragchain, size_t size)
{
  (void) fragchain;
  printf ("Yay! %zu bytes\n", size);
  struct serdata *sd = ddsrt_malloc (sizeof (*sd));
  ddsi_serdata_init (&sd->c, st, kind);
  sd->size = (uint32_t) size;
  sd->c.hash = st->serdata_basehash;
  return &sd->c;
}

static struct ddsi_serdata *serdata_to_untyped (const struct ddsi_serdata *d)
{
  // it doesn't matter all that much
  return ddsi_serdata_ref (d);
}

static bool serdata_eqkey (const struct ddsi_serdata *a, const struct ddsi_serdata *b)
{
  (void) a; (void) b;
  return true;
}

static uint32_t serdata_get_size (const struct ddsi_serdata *sd0)
{
  struct serdata *sd = (struct serdata *) sd0;
  return sd->size;
};

static size_t serdata_print (const struct ddsi_sertype *type, const struct ddsi_serdata *sd0, char *buf, size_t size)
{
  struct serdata *sd = (struct serdata *) sd0;
  (void) type;
  return (size_t) snprintf (buf, size, "(%"PRIu32" bytes)", sd->size);
}

static const struct ddsi_serdata_ops serdata_ops = {
  .from_ser = serdata_from_ser,
  .free = serdata_free,
  .to_untyped = serdata_to_untyped,
  .eqkey = serdata_eqkey,
  .get_size = serdata_get_size,
  .print = serdata_print
};

static void sertype_free (struct ddsi_sertype *st)
{
  ddsi_sertype_fini (st);
  ddsrt_free (st);
}

static uint32_t sertype_hash (const struct ddsi_sertype *st)
{
  (void) st;
  return 1;
}

static bool sertype_equal (const struct ddsi_sertype *a, const struct ddsi_sertype *b)
{
  (void) a; (void) b;
  return true;
}

// woefully incomplete set of operations, which we can get away with because
// we're not really doing anything anyway
static const struct ddsi_sertype_ops sertype_ops = {
  .version = ddsi_sertype_v0,
  .free = sertype_free,
  .hash = sertype_hash,
  .equal = sertype_equal
};

static struct ddsi_sertype *sertype_new (bool with_key)
{
  const size_t sizeof_type = 8u; // fictitious, we're not really doing anything
  struct ddsi_sertype *st = ddsrt_malloc (sizeof (*st));
  ddsi_sertype_init_props (st, "Q", &sertype_ops, &serdata_ops, sizeof_type, DDS_DATA_TYPE_IS_MEMCPY_SAFE | (with_key ? DDS_DATA_TYPE_CONTAINS_KEY : 0), DDS_DATA_REPRESENTATION_XCDR1 | DDS_DATA_REPRESENTATION_XCDR2, 0);
  return st;
}

struct rhc {
  struct ddsi_rhc c;
  bool stored;
};

static void rhc_free (struct ddsi_rhc *rhc) {
  (void) rhc;
}

static bool rhc_store (struct ddsi_rhc *rhc, const struct ddsi_writer_info *wrinfo, struct ddsi_serdata *sample, struct ddsi_tkmap_instance *tk)
{
  (void) wrinfo; (void) sample; (void) tk;
  struct rhc *x = (struct rhc *) rhc;
  x->stored = true;
  return true;
}

static void rhc_unregister_wr (struct ddsi_rhc *rhc, const struct ddsi_writer_info *wrinfo)
{
  (void) rhc; (void) wrinfo;
}

static void rhc_relinquish_ownership (struct ddsi_rhc *rhc, const uint64_t wr_iid)
{
  (void) rhc; (void) wr_iid;
}

static struct rhc rhc = {
  .c = {
    .ops = &(struct ddsi_rhc_ops){
      .store = rhc_store,
      .unregister_wr = rhc_unregister_wr,
      .relinquish_ownership = rhc_relinquish_ownership,
      .free = rhc_free
    }
  },
  .stored = false
};

static const ddsi_guid_t nullguid = { .prefix = { .u = { 0,0,0 } }, .entityid = { .u = 0 } };

static bool isnullguid (const ddsi_guid_t *guid)
{
  return guid->prefix.u[0] == 0 && guid->prefix.u[1] == 0 && guid->prefix.u[2] == 0 && guid->entityid.u == 0;
}

static void receive_packet_init (ddsi_guid_t *rdguid, ddsi_guid_t *wrguid, bool with_key, ddsi_seqno_t next_seqno)
{
#define UNILOC(k) { .kind = DDSI_LOCATOR_KIND_UDPv4, .address = {0,0,0,0, 0,0,0,0, 0,0,0,0, 192,16,1,k+1}, .port = 7410 }
  const ddsi_locator_t ucloc[2] = { UNILOC(0), UNILOC(1) };
  const ddsi_locator_t mcloc = {
    .kind = DDSI_LOCATOR_KIND_UDPv4, .address = {0,0,0,0, 0,0,0,0, 0,0,0,0, 239,255,0,1}, .port = 7400
  };
#define UNILOC1(k) { .next = NULL, .loc = ucloc[k] }
  const struct ddsi_locators_one ucloc1[2] = { UNILOC1(0), UNILOC1(1) };
  const struct ddsi_locators_one mcloc1 = { .next = NULL, .loc = mcloc };
#define UNILOCS(k) { .n = 1, .first = (struct ddsi_locators_one *) &ucloc1[k], .last = (struct ddsi_locators_one *) &ucloc1[k] }
  const ddsi_locators_t uclocs[2] = { UNILOCS(0), UNILOCS(1) };
  const ddsi_locators_t mclocs = { .n = 1, .first = (struct ddsi_locators_one *) &mcloc1, .last = (struct ddsi_locators_one *) &mcloc1 };
#define PLIST_PP(k) { \
    .present = PP_UNICAST_LOCATOR | PP_MULTICAST_LOCATOR | PP_DEFAULT_UNICAST_LOCATOR | PP_DEFAULT_MULTICAST_LOCATOR, \
    .unicast_locators = uclocs[k], \
    .multicast_locators = mclocs, \
    .default_unicast_locators = uclocs[k], \
    .default_multicast_locators = mclocs, \
    .metatraffic_unicast_locators = uclocs[k], \
    .metatraffic_multicast_locators = mclocs, \
    .qos = { \
      .present = DDSI_QP_LIVELINESS, \
      .liveliness = { .kind = DDS_LIVELINESS_AUTOMATIC, .lease_duration = DDS_INFINITY } \
    } \
  }
  const ddsi_plist_t plist_pp[2] = { PLIST_PP(0), PLIST_PP(1) };
  ddsi_guid_t rdppguid, wrppguid;

  setup_and_start ();
  ddsi_thread_state_awake (ddsi_lookup_thread_state(), &gv);
  if (isnullguid (rdguid))
    ddsi_generate_participant_guid (&rdppguid, &gv);
  else
  {
    rdppguid.prefix = rdguid->prefix;
    rdppguid.entityid.u = DDSI_ENTITYID_PARTICIPANT;
  }
  ddsi_new_participant (&rdppguid, &gv, 0, &plist_pp[0]);
  struct ddsi_participant * const pp = ddsi_entidx_lookup_participant_guid (gv.entity_index, &rdppguid);

  // construct sertype & register it
  struct ddsi_sertype * const st = sertype_new (with_key);
  ddsrt_mutex_lock (&gv.sertypes_lock);
  assert (ddsi_sertype_lookup_locked (&gv, st) == NULL);
  ddsi_sertype_register_locked (&gv, st);
  ddsrt_mutex_unlock (&gv.sertypes_lock);
  // drop initial reference: we don't need it anymore because it is registered now
  // (must be done outside sertypes_lock)
  ddsi_sertype_unref (st);

  struct ddsi_reader *rd;
  if (isnullguid (rdguid))
  {
    dds_return_t ret = ddsi_generate_reader_guid (rdguid, pp, st);
    assert (ret == DDS_RETCODE_OK);
    (void) ret;
  }
  ddsi_new_reader (&rd, rdguid, NULL, pp, "Q", st, &ddsi_default_qos_reader, &rhc.c, NULL, NULL, NULL);
  assert (ddsi_entidx_lookup_reader_guid (gv.entity_index, rdguid));
  // reader keeps sertype alive, so we can safely drop a reference here
  // (akin to deleting the topic after creating the reader in the API)
  ddsi_sertype_unref (st);

  // real guids never have the first 32-bits 0, so these are guaranteed unique
  if (isnullguid (wrguid))
  {
    wrppguid = (ddsi_guid_t){
      .prefix = { .u = { 0, 1, 1 } },
      .entityid = { .u = DDSI_ENTITYID_PARTICIPANT }
    };
  }
  else
  {
    wrppguid.prefix = wrguid->prefix;
    wrppguid.entityid.u = DDSI_ENTITYID_PARTICIPANT;
  }
  struct ddsi_addrset *proxypp_as = ddsi_new_addrset ();
  struct ddsi_proxy_participant *proxy_participant;
  ddsi_locator_t loc = ucloc[1]; loc.port = 1000;
  ddsi_add_locator_to_addrset (&gv, proxypp_as, &loc, gv.xmit_conns_data);
  ddsi_add_locator_to_addrset (&gv, proxypp_as, &mcloc, gv.xmit_conns_data);
  const uint32_t bes = 0
  | DDSI_BUILTIN_ENDPOINT_PARTICIPANT_MESSAGE_DATA_WRITER;
  ddsi_new_proxy_participant (&proxy_participant, &gv, &wrppguid, bes, proxypp_as, ddsi_ref_addrset (proxypp_as), &plist_pp[1], DDS_INFINITY, DDSI_VENDORID_ECLIPSE, ddsrt_time_wallclock (), 1);
  assert (proxy_participant != NULL);

  if (isnullguid (wrguid))
  {
    wrguid->prefix = wrppguid.prefix;
    wrguid->entityid.u = DDSI_ENTITYID_ALLOCSTEP | DDSI_ENTITYID_SOURCE_USER;
    if (with_key)
      wrguid->entityid.u |= DDSI_ENTITYID_KIND_WRITER_WITH_KEY;
    else
      wrguid->entityid.u |= DDSI_ENTITYID_KIND_WRITER_NO_KEY;
  };

  struct ddsi_proxy_writer *pwr;
  if (ddsi_is_builtin_endpoint (wrguid->entityid, DDSI_VENDORID_UNKNOWN))
  {
    pwr = ddsi_entidx_lookup_proxy_writer_guid (gv.entity_index, wrguid);
  }
  else
  {
    ddsi_plist_t plist_wr = { .present = 0, .qos = ddsi_default_qos_writer };
    plist_wr.qos.present |= DDSI_QP_TOPIC_NAME | DDSI_QP_TYPE_NAME;
    plist_wr.qos.reliability.kind = DDS_RELIABILITY_RELIABLE;
    plist_wr.qos.topic_name = "Q";
    plist_wr.qos.type_name = "Q";
    struct ddsi_addrset *wr_as = ddsi_new_addrset ();
    ddsi_add_locator_to_addrset (&gv, wr_as, &loc, gv.xmit_conns_data);
    ddsi_add_locator_to_addrset (&gv, wr_as, &mcloc, gv.xmit_conns_data);
    //int ddsi_new_proxy_writer (struct ddsi_proxy_writer **proxy_writer, struct ddsi_domaingv *gv, const struct ddsi_guid *ppguid, const struct ddsi_guid *guid, struct ddsi_addrset *as, const ddsi_plist_t *plist, struct ddsi_dqueue *dqueue, struct ddsi_xeventq *evq, ddsrt_wctime_t timestamp, ddsi_seqno_t seq)
    ddsi_new_proxy_writer (&pwr, &gv, &wrppguid, wrguid, wr_as, &plist_wr, gv.user_dqueue, gv.xevents, ddsrt_time_wallclock (), 1);
    ddsi_unref_addrset (wr_as);
  }
  ddsi_thread_state_asleep (ddsi_lookup_thread_state ());
  assert (pwr);

  // pretend we have received a heartbeat and that the next_seqno
  // is the next expected sequence number
  struct ddsi_network_packet_info pktinfo;
  ddsi_conn_locator (gv.xmit_conns_meta[0], &pktinfo.src);
  pktinfo.dst.kind = DDSI_LOCATOR_KIND_INVALID;
  pktinfo.if_index = 0;

  // Process the packet we so carefully constructed above as if it was received
  // over the network.  Stack is deaf (and mute), so there is no risk that the
  // message gets dropped because some buffer is full
  struct ddsi_rmsg *rmsg = ddsi_rmsg_new (rbufpool);
  unsigned char *buf = (unsigned char *) DDSI_RMSG_PAYLOAD (rmsg);
  const ddsi_guid_prefix_t gp = ddsi_hton_guid_prefix (wrguid->prefix);
  const ddsi_guid_prefix_t dgp = ddsi_hton_guid_prefix (rdguid->prefix);
  const unsigned char rtps_message[] = {
    'R', 'T', 'P', 'S',
    2, 5, gp.s[0], gp.s[1],
    gp.s[0], gp.s[1], gp.s[2], gp.s[3],
    gp.s[4], gp.s[5], gp.s[6], gp.s[7],
    gp.s[8], gp.s[9], gp.s[10], gp.s[11],
    DDSI_RTPS_SMID_INFO_DST, 0, SER16BE(3 * 4),
    dgp.s[0], dgp.s[1], dgp.s[2], dgp.s[3],
    dgp.s[4], dgp.s[5], dgp.s[6], dgp.s[7],
    dgp.s[8], dgp.s[9], dgp.s[10], dgp.s[11],
    DDSI_RTPS_SMID_HEARTBEAT, 0, SER16BE(7 * 4),
    SER32BE(0),//rdid.u),
    SER32BE(wrguid->entityid.u),
    SER64BE(next_seqno),
    SER64BE(next_seqno-1),
    SER32BE(1)
  };
  memcpy (buf, rtps_message, sizeof (rtps_message));
  ddsi_rmsg_setsize (rmsg, (uint32_t) sizeof (rtps_message));
  struct ddsi_thread_state * const thrst = ddsi_lookup_thread_state ();
  ddsi_handle_rtps_message (thrst, &gv, gv.data_conn_uc[0], NULL, rbufpool, rmsg, (uint32_t) sizeof (rtps_message), &pktinfo);
  ddsi_rmsg_commit (rmsg);
}

static void receive_packet_fini (void)
{
  stop_and_teardown ();
}

static ddsi_guid_t ddsi_guid_from_octets (const unsigned char x[16])
{
  ddsi_guid_t y;
  memcpy (&y, x, sizeof (y));
  return ddsi_ntoh_guid (y);
}

CU_Test (ddsi_receive_packet, rti_dispose_with_key)
{
  ddsi_guid_t rdguid = nullguid;
  ddsi_guid_t wrguid = ddsi_guid_from_octets (((unsigned char[]){
    0x1, 0x1, 0x5c, 0x45, 0x1f, 0x8c, 0x14, 0xb5, 0xdf, 0x19, 0xb3, 0xbd,
    0x80, 0x0, 0x0, 0x2}));
  //   Real-Time Publish-Subscribe Wire Protocol
  //   Magic: RTPS
  //   Protocol version: 2.5
  //   vendorId: 01.01 (Real-Time Innovations, Inc. - Connext DDS)
  //   guidPrefix: 01015c451f8c14b5df19b3bd
  //   Default port mapping (Based on calculated domainId. Might not be accurate): MULTICAST_USERTRAFFIC, domainId=0
  //   submessageId: INFO_TS (0x09)
  //   submessageId: DATA (0x15)
  //       Flags: 0x0b, Serialized Key, Inline QoS, Endianness
  //       octetsToNextHeader: 88
  //       0000 0000 0000 0000 = Extra flags: 0x0000
  //       Octets to inline QoS: 16
  //       readerEntityId: ENTITYID_UNKNOWN (0x00000000)
  //       writerEntityId: 0x80000002 (Application-defined writer (with key): 0x800000)
  //       writerSeqNumber: 32
  //       inlineQos:
  //           PID_KEY_HASH
  //               parameterId: PID_KEY_HASH (0x0070)
  //               parameterLength: 16
  //               guid: d41c500b:dd937e4b:5a01e791:2e41a06d
  //           PID_STATUS_INFO
  //               parameterId: PID_STATUS_INFO (0x0071)
  //               parameterLength: 4
  //               Flags: 0x00000001, Disposed
  //           PID_SENTINEL
  //       serializedKey
  //           encapsulation kind: PL_CDR_LE (0x0003)
  //           encapsulation options: 0x0000
  //           serializedData
  //               Member (id = 79104952, len = 16)
  //                   Member ID: 79104952
  //                   Member length: 16
  //                   Member value: 56464455664256b4d3229be867453e22
  const unsigned char rtps_message[] = {
    0x52, 0x54, 0x50, 0x53, 0x2, 0x5, 0x1, 0x1, 0x1, 0x1, 0x5c, 0x45, 0x1f, 0x8c, 0x14,
    0xb5, 0xdf, 0x19, 0xb3, 0xbd, 0x9, 0x1, 0x8, 0x0, 0x75, 0x36, 0x2b, 0x68, 0xa9, 0xca,
    0x85, 0x9e, 0x15, 0xb, 0x58, 0x0, 0x0, 0x0, 0x10, 0x0, 0x0, 0x0, 0x0, 0x0, 0x80, 0x0,
    0x0, 0x2, 0x0, 0x0, 0x0, 0x0, 0x20, 0x0, 0x0, 0x0, 0x70, 0x0, 0x10, 0x0, 0xd4, 0x1c,
    0x50, 0xb, 0xdd, 0x93, 0x7e, 0x4b, 0x5a, 0x1, 0xe7, 0x91, 0x2e, 0x41, 0xa0, 0x6d, 0x71,
    0x0, 0x4, 0x0, 0x0, 0x0, 0x0, 0x1, 0x1, 0x0, 0x0, 0x0, 0x0, 0x3, 0x0, 0x0, 0x1, 0x3f,
    0x8, 0x0, 0xb8, 0xb, 0xb7, 0x4, 0x10, 0x0, 0x0, 0x0, 0x56, 0x46, 0x44, 0x55, 0x66,
    0x42, 0x56, 0xb4, 0xd3, 0x22, 0x9b, 0xe8, 0x67, 0x45, 0x3e, 0x22, 0x2, 0x7f, 0x0, 0x0
  };

  receive_packet_init (&rdguid, &wrguid, true, 32);

  struct ddsi_network_packet_info pktinfo;
  ddsi_conn_locator (gv.xmit_conns_meta[0], &pktinfo.src);
  pktinfo.dst.kind = DDSI_LOCATOR_KIND_INVALID;
  pktinfo.if_index = 0;

  // Process the packet we so carefully constructed above as if it was received
  // over the network.  Stack is deaf (and mute), so there is no risk that the
  // message gets dropped because some buffer is full
  struct ddsi_rmsg *rmsg = ddsi_rmsg_new (rbufpool);
  unsigned char *buf = (unsigned char *) DDSI_RMSG_PAYLOAD (rmsg);
  memcpy (buf, rtps_message, sizeof (rtps_message));
  ddsi_rmsg_setsize (rmsg, (uint32_t) sizeof (rtps_message));

  struct ddsi_thread_state * const thrst = ddsi_lookup_thread_state ();
  ddsi_handle_rtps_message (thrst, &gv, gv.data_conn_uc[0], NULL, rbufpool, rmsg, (uint32_t) sizeof (rtps_message), &pktinfo);
  ddsi_rmsg_commit (rmsg);

  receive_packet_fini ();
  CU_ASSERT_NEQ (rhc.stored, 0);
}

CU_Test (ddsi_receive_packet, data_with_bad_octetsToInlineQos)
{
  ddsi_guid_t rdguid = nullguid;
  ddsi_guid_t wrguid = ddsi_guid_from_octets (((unsigned char[]){
    0x01,0x10,0xe8,0x8c,0x42,0x17,0xa6,0xb4,0x14,0x83,0xa5,0x4d,
    0x00,0x02,0x00,0xc2}));
  const unsigned char rtps_message[] = {
    0x52,0x54,0x50,0x53,
    0x02,0x05,
    0x01,0x10,
    0x01,0x10,0xe8,0x8c,
    0x42,0x17,0xa6,0xb4,0x14,0x83,0xa5,0x4d,
    0x09,0x01,0x08,0x00,
    0x69,0x5d,0xe7,0x69,0xe4,0x26,0x6d,0x8f,
    0x15,0x01,0x30,0x00,
    0x00,0x00,
    0xfc,0xff,
    0x00,0x00,0x00,0x00,
    0x00,0x02,0x00,0xc2,
    0x00,0x00,0x00,0x00,
    0xa0,0x03,0x00,0x00,
    0x00,0x01,0x00,0x00,
    0x01,0x10,0xe8,0x8c,
    0x42,0x17,0xa6,0xb4,
    0x14,0x83,0xa5,0x4d,
    0x00,0x00,0x00,0x01,
    0x01,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,
    0x07,0x03,0x1c,0x00,
    0x00,0x00,0x00,0x00,
    0x00,0x02,0x00,0xc2,
    0x00,0x00,0x00,0x00,
    0xa0,0x03,0x00,0x00,
    0x00,0x00,0x00,0x00,
    0xa0,0x03,0x00,0x00,
    0x9f,0x03,0x00,0x00
  };
  const ddsi_seqno_t seqno = 0x3a0;

  ddsrt_atomic_st32 (&logger_arg.match, 0);
  receive_packet_init (&rdguid, &wrguid, true, seqno);

  struct ddsi_network_packet_info pktinfo;
  ddsi_conn_locator (gv.xmit_conns_meta[0], &pktinfo.src);
  pktinfo.dst.kind = DDSI_LOCATOR_KIND_INVALID;
  pktinfo.if_index = 0;

  // Process the packet we so carefully constructed above as if it was received
  // over the network.  Stack is deaf (and mute), so there is no risk that the
  // message gets dropped because some buffer is full
  struct ddsi_rmsg *rmsg = ddsi_rmsg_new (rbufpool);
  unsigned char *buf = (unsigned char *) DDSI_RMSG_PAYLOAD (rmsg);
  memcpy (buf, rtps_message, sizeof (rtps_message));
  ddsi_rmsg_setsize (rmsg, (uint32_t) sizeof (rtps_message));

  struct ddsi_thread_state * const thrst = ddsi_lookup_thread_state ();
  ddsi_handle_rtps_message (thrst, &gv, gv.data_conn_uc[0], NULL, rbufpool, rmsg, (uint32_t) sizeof (rtps_message), &pktinfo);
  ddsi_rmsg_commit (rmsg);

  receive_packet_fini ();
  CU_ASSERT_EQ (ddsrt_atomic_ld32 (&logger_arg.match), 1);
}

// Feeds a single submessage to the receive path, as if sent by the proxy writer's
// participant; "tail" is what follows the readerId and the writerId.  Returns
// whether it was reported as malformed.
static uint32_t receive_submsg (unsigned char smid, const unsigned char *tail, size_t tailsize)
{
  ddsi_guid_t rdguid = nullguid;
  ddsi_guid_t wrguid = nullguid;

  // the HEARTBEAT that the initialization sends has firstSN = 1, lastSN = 0
  ddsrt_atomic_st32 (&logger_arg.match, 0);
  receive_packet_init (&rdguid, &wrguid, true, 1);
  CU_ASSERT_EQ (ddsrt_atomic_ld32 (&logger_arg.match), 0);

  struct ddsi_network_packet_info pktinfo;
  ddsi_conn_locator (gv.xmit_conns_meta[0], &pktinfo.src);
  pktinfo.dst.kind = DDSI_LOCATOR_KIND_INVALID;
  pktinfo.if_index = 0;

  // a NACKFRAG needs a reader, the others accept an unspecified one
  const uint32_t rdid = (smid == DDSI_RTPS_SMID_NACK_FRAG) ? rdguid.entityid.u : 0;
  const uint16_t submsgsize = (uint16_t) (2 * 4 + tailsize);
  struct ddsi_rmsg *rmsg = ddsi_rmsg_new (rbufpool);
  unsigned char *buf = (unsigned char *) DDSI_RMSG_PAYLOAD (rmsg);
  const ddsi_guid_prefix_t gp = ddsi_hton_guid_prefix (wrguid.prefix);
  const ddsi_guid_prefix_t dgp = ddsi_hton_guid_prefix (rdguid.prefix);
  const unsigned char rtps_message[] = {
    'R', 'T', 'P', 'S',
    2, 5, gp.s[0], gp.s[1],
    gp.s[0], gp.s[1], gp.s[2], gp.s[3],
    gp.s[4], gp.s[5], gp.s[6], gp.s[7],
    gp.s[8], gp.s[9], gp.s[10], gp.s[11],
    DDSI_RTPS_SMID_INFO_DST, 0, SER16BE(3 * 4),
    dgp.s[0], dgp.s[1], dgp.s[2], dgp.s[3],
    dgp.s[4], dgp.s[5], dgp.s[6], dgp.s[7],
    dgp.s[8], dgp.s[9], dgp.s[10], dgp.s[11],
    smid, 0, SER16BE(submsgsize),
    SER32BE(rdid),
    SER32BE(wrguid.entityid.u)
  };
  const uint32_t size = (uint32_t) (sizeof (rtps_message) + tailsize);
  memcpy (buf, rtps_message, sizeof (rtps_message));
  memcpy (buf + sizeof (rtps_message), tail, tailsize);
  ddsi_rmsg_setsize (rmsg, size);

  struct ddsi_thread_state * const thrst = ddsi_lookup_thread_state ();
  ddsi_handle_rtps_message (thrst, &gv, gv.data_conn_uc[0], NULL, rbufpool, rmsg, size, &pktinfo);
  ddsi_rmsg_commit (rmsg);

  receive_packet_fini ();
  return ddsrt_atomic_ld32 (&logger_arg.match);
}

// SEQUENCENUMBER_UNKNOWN is { high = -1, low = 0 }
#define SEQNO_UNKNOWN (UINT64_C (0xffffffff) << 32)

CU_Test (ddsi_receive_packet, heartbeat_seqno)
{
  const struct { uint64_t firstSN, lastSN; uint32_t malformed; } tests[] = {
    { 1, 1, 0 },
    { 3, 2, 0 }, // lastSN = firstSN - 1: no data
    { 3, 1, 1 },
    { 2, 0, 1 }, // lastSN = 0 only goes with firstSN = 1
    { 0, 0, 1 },
    { 0, 1, 1 },
    { 1, UINT64_MAX, 1 }, // -1
    { 1, SEQNO_UNKNOWN, 1 },
    { 1, (uint64_t) INT64_MIN, 1 },
    { SEQNO_UNKNOWN, SEQNO_UNKNOWN, 1 },
    { UINT64_MAX, 1, 1 }
  };
  for (size_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    const unsigned char tail[] = {
      SER64BE(tests[i].firstSN),
      SER64BE(tests[i].lastSN),
      SER32BE(2)
    };
    printf ("heartbeat firstSN %"PRIx64" lastSN %"PRIx64"\n", tests[i].firstSN, tests[i].lastSN);
    CU_ASSERT_EQ (receive_submsg (DDSI_RTPS_SMID_HEARTBEAT, tail, sizeof (tail)), tests[i].malformed);
  }
}

CU_Test (ddsi_receive_packet, heartbeatfrag_seqno)
{
  const struct { uint64_t writerSN; uint32_t lastFragmentNum; uint32_t malformed; } tests[] = {
    { 1, 1, 0 },
    { 1, 0, 1 },
    { 0, 1, 1 },
    { UINT64_MAX, 1, 1 }, // -1
    { SEQNO_UNKNOWN, 1, 1 },
    { (uint64_t) INT64_MIN, 1, 1 }
  };
  for (size_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    const unsigned char tail[] = {
      SER64BE(tests[i].writerSN),
      SER32BE(tests[i].lastFragmentNum),
      SER32BE(1)
    };
    printf ("heartbeatfrag writerSN %"PRIx64" lastFragmentNum %"PRIu32"\n", tests[i].writerSN, tests[i].lastFragmentNum);
    CU_ASSERT_EQ (receive_submsg (DDSI_RTPS_SMID_HEARTBEAT_FRAG, tail, sizeof (tail)), tests[i].malformed);
  }
}

CU_Test (ddsi_receive_packet, nackfrag_seqno)
{
  const struct { uint64_t writerSN; uint32_t malformed; } tests[] = {
    { 1, 0 },
    { 0, 1 },
    { UINT64_MAX, 1 }, // -1
    { SEQNO_UNKNOWN, 1 },
    { (uint64_t) INT64_MIN, 1 }
  };
  for (size_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    // fragmentNumberState: base 1, 1 bit, which is set
    const unsigned char tail[] = {
      SER64BE(tests[i].writerSN),
      SER32BE(1),
      SER32BE(1),
      SER32BE(UINT32_C (1) << 31),
      SER32BE(1)
    };
    printf ("nackfrag writerSN %"PRIx64"\n", tests[i].writerSN);
    CU_ASSERT_EQ (receive_submsg (DDSI_RTPS_SMID_NACK_FRAG, tail, sizeof (tail)), tests[i].malformed);
  }
}

struct dqueue_sync {
  ddsrt_mutex_t lock;
  ddsrt_cond_t cond;
  bool done;
};

static void dqueue_sync_cb (void *varg)
{
  struct dqueue_sync *arg = varg;
  ddsrt_mutex_lock (&arg->lock);
  arg->done = true;
  ddsrt_cond_broadcast (&arg->cond);
  ddsrt_mutex_unlock (&arg->lock);
}

static void wait_for_builtins_dqueue (void)
{
  // Everything enqueued before the callback has been processed once the callback runs
  struct dqueue_sync arg = { .done = false };
  ddsrt_mutex_init (&arg.lock);
  ddsrt_cond_init (&arg.cond);
  ddsi_dqueue_enqueue_callback (gv.builtins_dqueue, dqueue_sync_cb, &arg);
  ddsrt_mutex_lock (&arg.lock);
  while (!arg.done)
    ddsrt_cond_wait (&arg.cond, &arg.lock);
  ddsrt_mutex_unlock (&arg.lock);
  ddsrt_cond_destroy (&arg.cond);
  ddsrt_mutex_destroy (&arg.lock);
}

static void receive_spdp_with_unknown_participant_guid (bool dispose)
{
  // SPDP DATA(p) from a source with an all-zero GUID prefix, carrying an all-zero
  // PID_PARTICIPANT_GUID (i.e., GUID_UNKNOWN). The GUID prefix matches the RTPS
  // header so the check on the source prefix passes, but GUID_UNKNOWN is never
  // a valid participant GUID.
  unsigned char rtps_message[] = {
    'R','T','P','S', 0x02,0x05, 0x01,0x10,
    0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00, // guid prefix
    0x15,0x07,0x54,0x00, // DATA, flags E|Q|D, octetsToNextHeader = 84
    0x00,0x00, 0x10,0x00, // extra flags, octetsToInlineQos
    0x00,0x01,0x00,0xc7, // reader: SPDP reader
    0x00,0x01,0x00,0xc2, // writer: SPDP writer
    0x00,0x00,0x00,0x00, 0x01,0x00,0x00,0x00, // seq# 1
    0x71,0x00,0x04,0x00, 0x00,0x00,0x00,0x00, // PID_STATUS_INFO (patched below)
    0x01,0x00,0x00,0x00, // PID_SENTINEL
    0x00,0x03,0x00,0x00, // PL_CDR_LE
    0x50,0x00,0x10,0x00, // PID_PARTICIPANT_GUID: GUID_UNKNOWN
    0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,
    0x58,0x00,0x04,0x00, 0x3f,0x0c,0x00,0x00, // PID_BUILTIN_ENDPOINT_SET
    0x15,0x00,0x04,0x00, 0x02,0x05,0x00,0x00, // PID_PROTOCOL_VERSION
    0x16,0x00,0x04,0x00, 0x01,0x10,0x00,0x00, // PID_VENDORID
    0x01,0x00,0x00,0x00  // PID_SENTINEL
  };
  if (dispose)
    rtps_message[51] = DDSI_STATUSINFO_DISPOSE | DDSI_STATUSINFO_UNREGISTER;

  setup_and_start ();

  // Source address must not be one of our own, or the SPDP message gets discarded
  // as one we sent ourselves, but it must be reachable or it gets discarded because there
  // is no address for the participant: so use our own address with another port number
  ddsi_locator_t src = gv.intf_xlocators[0].c;
  src.port = (src.port == 7410) ? 7412 : 7410;
  struct ddsi_network_packet_info pktinfo = {
    .src = src,
    .dst = { .kind = DDSI_LOCATOR_KIND_INVALID },
    .if_index = 0
  };

  struct ddsi_rmsg *rmsg = ddsi_rmsg_new (rbufpool);
  unsigned char *buf = (unsigned char *) DDSI_RMSG_PAYLOAD (rmsg);
  memcpy (buf, rtps_message, sizeof (rtps_message));
  ddsi_rmsg_setsize (rmsg, (uint32_t) sizeof (rtps_message));

  struct ddsi_thread_state * const thrst = ddsi_lookup_thread_state ();
  ddsi_handle_rtps_message (thrst, &gv, gv.data_conn_uc[0], NULL, rbufpool, rmsg, (uint32_t) sizeof (rtps_message), &pktinfo);
  ddsi_rmsg_commit (rmsg);
  wait_for_builtins_dqueue ();

  ddsi_thread_state_awake (thrst, &gv);
  CU_ASSERT (ddsi_entidx_lookup_guid_untyped (gv.entity_index, &nullguid) == NULL);
  ddsi_thread_state_asleep (thrst);

  stop_and_teardown ();
}

CU_Test (ddsi_receive_packet, spdp_alive_with_unknown_participant_guid)
{
  receive_spdp_with_unknown_participant_guid (false);
}

CU_Test (ddsi_receive_packet, spdp_dead_with_unknown_participant_guid)
{
  receive_spdp_with_unknown_participant_guid (true);
}
