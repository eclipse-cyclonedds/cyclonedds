/*
 * fuzz_rtps_seq.c — stateful multi-datagram harness for ddsi_handle_rtps_message.
 *
 * Threat model: RTPS is the wire protocol a remote DDS peer speaks to Cyclone;
 * ddsi_handle_rtps_message is the single entry every received datagram takes.
 * The existing fuzz_handle_rtps_message harness re-creates and re-destroys the
 * whole DDSI domain per input (ddsi_init/ddsi_fini in LLVMFuzzerTestOneInput),
 * so no protocol state can ever accumulate: per-target coverage (2026-11-27)
 * shows ddsi_typelookup.c at 0/509 lines, ddsi_endpoint_match at 524/1494,
 * ddsi_proxy_participant at 322/447, ddsi_radmin reassembly and ddsi_plist deep
 * paths dark. Real sessions build state across datagrams: SPDP announces
 * create proxy participants, subsequent DATA/ACKNACK/HEARTBEAT/GAP submessages
 * address those participants, TypeLookup requests hit the TL service, DATA
 * fragments reassemble in ddsi_radmin.
 *
 * This harness keeps the DDSI domain (gv, thread state, fake vnet connection,
 * receive buffer pool) persistent across inputs and feeds a *sequence* of
 * datagrams per input: byte 0 is a flags byte (bit 0: full domain reset before
 * this input; the domain is also force-reset every 256 inputs to bound state
 * growth), then a sequence of 2-byte big-endian length-prefixed datagrams, up
 * to 16 per input. Each datagram is delivered through ddsi_handle_rtps_message
 * on the same gv, exactly as the network receive path would.
 *
 * Persistent-but-reachable state follows the in-tree fuzz_handshake pattern
 * (static gv, initialized once, never finalized), so sanitizer leak checks at
 * exit see reachable, not leaked, memory.
 *
 * Expected bug classes: memory safety (plist parameter parsing, fragment
 * reassembly, proxy participant/endpoint lifecycle, TypeLookup handling),
 * logic/assertion violations in the reliability and discovery state machines.
 */

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <dds/dds.h>

#include "../fuzz_common.h"

#include "dds/ddsrt/heap.h"
#include "dds/ddsi/ddsi_iid.h"
#include "ddsi__thread.h"
#include "dds/ddsi/ddsi_domaingv.h"
#include "dds/ddsi/ddsi_entity.h"
#include "ddsi__radmin.h"
#include "dds/ddsi/ddsi_plist.h"
#include "ddsi__transmit.h"
#include "ddsi__receive.h"
#include "ddsi__xmsg.h"
#include "ddsi__addrset.h"
#include "dds/ddsi/ddsi_tkmap.h"
#include "dds/ddsi/ddsi_sertype.h"
#include "dds/ddsi/ddsi_serdata.h"
#include "dds/ddsi/ddsi_builtin_topic_if.h"
#include "ddsi__vnet.h"
#include "ddsi__tran.h"
#include "dds/ddsi/ddsi_init.h"
#include "dds/ddsi/ddsi_entity_index.h"
#include "dds__whc.h"
#include "dds__types.h"

#define MAX_DATAGRAMS 16
#define FORCE_RESET_INTERVAL 256

static struct ddsi_cfgst *cfgst;
static struct ddsi_domaingv gv;
static struct ddsi_tran_conn *fakeconn;
static struct ddsi_tran_factory *fakenet;
static struct ddsi_thread_state *thrst;
static struct ddsi_rbufpool *rbpool;
static int domain_up;
static unsigned long inputs_since_reset;

static void null_log_sink(void *varg, const dds_log_data_t *msg)
{
  (void) varg;
  (void) msg;
}

static void domain_init(void)
{
  ddsi_iid_init();
  ddsi_thread_states_init();

  // register the main thread, then claim it as spawned by Cyclone because the
  // internal processing has various asserts that it isn't an application
  // thread doing the dirty work
  thrst = ddsi_lookup_thread_state();
  thrst->state = DDSI_THREAD_STATE_ALIVE;
  ddsrt_atomic_stvoidp(&thrst->gv, &gv);

  memset(&gv, 0, sizeof (gv));
  ddsi_config_init_default(&gv.config);
  gv.config.transport_selector = DDSI_TRANS_NONE;

  ddsi_config_domain_init(&gv, cfgst);
  dds_set_log_sink(null_log_sink, NULL);
  dds_set_trace_sink(null_log_sink, NULL);

  ddsi_init(&gv, NULL);

  ddsi_vnet_init(&gv, "fake", 123);
  fakenet = ddsi_factory_find(&gv, "fake");
  ddsi_factory_create_conn(&fakeconn, fakenet, 0, &(const struct ddsi_tran_qos){.m_purpose = DDSI_TRAN_QOS_XMIT_UC, .m_interface = &gv.interfaces[0]});

  rbpool = ddsi_rbufpool_new(&gv.logconfig, gv.config.rbuf_size, gv.config.rmsg_chunk_size);
  ddsi_rbufpool_setowner(rbpool, ddsrt_thread_self());

  domain_up = 1;
}

static void domain_fini(void)
{
  if (!domain_up)
    return;
  ddsi_fini(&gv);
  ddsi_rbufpool_free(rbpool);
  ddsrt_free(fakeconn);
  ddsi_config_domain_fini(&gv, cfgst);
  thrst->state = DDSI_THREAD_STATE_LAZILY_CREATED;
  ddsi_thread_states_fini();
  ddsi_iid_fini();
  domain_up = 0;
}

static void deliver_one(const uint8_t *data, size_t size)
{
  if (size >= 65536)
    return;
  ddsi_guid_prefix_t guidprefix = { 0 };
  struct ddsi_network_packet_info pktinfo = { 0 };
  struct ddsi_rmsg *rmsg = ddsi_rmsg_new(rbpool);
  if (rmsg == NULL)
    return;
  unsigned char *buff = (unsigned char *) DDSI_RMSG_PAYLOAD(rmsg);
  memcpy(buff, data, size);
  ddsi_rmsg_setsize(rmsg, (uint32_t) size);
  ddsi_handle_rtps_message(thrst, &gv, fakeconn, &guidprefix, rbpool, rmsg, size, &pktinfo);
  ddsi_rmsg_commit(rmsg);
}

int LLVMFuzzerInitialize(int *argc, char ***argv)
{
  (void) argc;
  (void) argv;
  memset(&gv, 0, sizeof (gv));
  domain_init();
  return 0;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
  if (size < 3)
    return 0;

  inputs_since_reset++;
  if ((data[0] & 1) || domain_up == 0 || inputs_since_reset >= FORCE_RESET_INTERVAL) {
    domain_fini();
    domain_init();
    inputs_since_reset = 0;
  }

  struct src {
    const uint8_t *d;
    size_t rem;
  } s = { data + 1, size - 1 };

  for (unsigned i = 0; i < MAX_DATAGRAMS && s.rem >= 2; i++) {
    size_t len = (size_t) s.d[0] << 8 | s.d[1];
    s.d += 2; s.rem -= 2;
    if (len == 0)
      continue;
    if (len > s.rem)
      len = s.rem;
    deliver_one(s.d, len);
    s.d += len; s.rem -= len;
  }
  return 0;
}
