// Copyright(c) 2026 ZettaScale Technology and others
//
// This program and the accompanying materials are made available under the
// terms of the Eclipse Public License v. 2.0 which is available at
// http://www.eclipse.org/legal/epl-2.0, or the Eclipse Distribution License
// v. 1.0 which is available at
// http://www.eclipse.org/org/documents/edl-v10.php.
//
// SPDX-License-Identifier: EPL-2.0 OR BSD-3-Clause

#include <stdlib.h>
#include <string.h>

#include "dds/dds.h"
#include "CUnit/Test.h"

#include "dds/ddsrt/bswap.h"
#include "dds/ddsrt/heap.h"
#include "dds/ddsrt/string.h"
#include "dds/ddsrt/sync.h"
#include "dds/ddsrt/sockets.h"
#include "dds/ddsrt/avl.h"
#include "dds/ddsi/ddsi_domaingv.h"
#include "dds/ddsi/ddsi_entity_index.h"
#include "dds/ddsi/ddsi_proxy_participant.h"
#include "dds/ddsi/ddsi_proxy_endpoint.h"
#include "dds/ddsi/ddsi_thread.h"
#include "ddsi__plist.h"
#include "ddsi__security_omg.h"
#include "dds__entity.h"

#include "common/config_env.h"
#include "common/test_identity.h"
#include "common/test_utils.h"
#include "common/security_config_test_utils.h"

/* Two domains with the real security plugins, both authenticating participants
   (allow_unauthenticated_participants = false, join access control enabled).
   Discovery tracing is enabled so the test can observe what the SPDP dispose
   handler decided. */
static const char *config =
    "${CYCLONEDDS_URI}${CYCLONEDDS_URI:+,}"
    "<Domain id=\"any\">"
    "  <Discovery>"
    "    <ExternalDomainId>0</ExternalDomainId>"
    "    <Tag>\\${CYCLONEDDS_PID}</Tag>"
    "  </Discovery>"
    "  <Tracing><Category>discovery</Category><OutputFile>stderr</OutputFile></Tracing>"
    "  <Security>"
    "    <Authentication>"
    "      <Library finalizeFunction=\"finalize_authentication\" initFunction=\"init_authentication\"/>"
    "      <IdentityCertificate>data:,"TEST_IDENTITY1_CERTIFICATE"</IdentityCertificate>"
    "      <PrivateKey>data:,"TEST_IDENTITY1_PRIVATE_KEY"</PrivateKey>"
    "      <IdentityCA>data:,"TEST_IDENTITY_CA1_CERTIFICATE"</IdentityCA>"
    "    </Authentication>"
    "    <AccessControl>"
    "      <Library finalizeFunction=\"finalize_access_control\" initFunction=\"init_access_control\"/>"
    "      <Governance><![CDATA[data:,${GOVERNANCE_DATA}]]></Governance>"
    "      <PermissionsCA>file:" COMMON_ETC_PATH("default_permissions_ca.pem") "</PermissionsCA>"
    "      <Permissions>file:" COMMON_ETC_PATH("default_permissions.p7s") "</Permissions>"
    "    </AccessControl>"
    "    <Cryptographic>"
    "      <Library finalizeFunction=\"finalize_crypto\" initFunction=\"init_crypto\"/>"
    "    </Cryptographic>"
    "  </Security>"
    "</Domain>";

#define DDS_DOMAINID1 0
#define DDS_DOMAINID2 1

static dds_entity_t g_domain1, g_domain2;
static dds_entity_t g_participant1, g_participant2;

/* Trace sink state: number of times the SPDP dispose handler refused to delete the victim */
static ddsrt_mutex_t g_log_lock;
static char g_victim_guid_str[64];
static int g_log_not_allowed;

static void trace_sink (void *ptr, const dds_log_data_t *data)
{
  (void) ptr;
  ddsrt_mutex_lock (&g_log_lock);
  if (g_victim_guid_str[0] && strstr (data->message, "SPDP ST") && strstr (data->message, g_victim_guid_str) && strstr (data->message, " not allowed"))
    g_log_not_allowed++;
  ddsrt_mutex_unlock (&g_log_lock);
}

static void reset_log_counters (void)
{
  ddsrt_mutex_lock (&g_log_lock);
  g_log_not_allowed = 0;
  ddsrt_mutex_unlock (&g_log_lock);
}

static void spdp_dispose_init (DDS_Security_ProtectionKind discovery_pk)
{
  ddsrt_mutex_init (&g_log_lock);
  g_victim_guid_str[0] = 0;
  reset_log_counters ();
  dds_set_trace_sink (trace_sink, NULL);

  char *gov_topic_rule = get_governance_topic_rule ("*", discovery_pk != PK_N, false, true, true, PK_N, BPK_N);
  char *gov_config_signed = get_governance_config (false, true, discovery_pk, PK_N, PK_N, gov_topic_rule, false);
  struct kvp config_vars[] = {
    { "GOVERNANCE_DATA", gov_config_signed, 1 },
    { NULL, NULL, 0 }
  };
  char *conf = ddsrt_expand_vars_sh (config, &expand_lookup_vars_env, config_vars);
  CU_ASSERT_EQ_FATAL (expand_lookup_unmatched (config_vars), 0);
  g_domain1 = dds_create_domain (DDS_DOMAINID1, conf);
  CU_ASSERT_GT_FATAL (g_domain1, 0);
  g_domain2 = dds_create_domain (DDS_DOMAINID2, conf);
  CU_ASSERT_GT_FATAL (g_domain2, 0);
  ddsrt_free (conf);
  ddsrt_free (gov_config_signed);
  ddsrt_free (gov_topic_rule);

  g_participant1 = dds_create_participant (DDS_DOMAINID1, NULL, NULL);
  CU_ASSERT_GT_FATAL (g_participant1, 0);
  g_participant2 = dds_create_participant (DDS_DOMAINID2, NULL, NULL);
  CU_ASSERT_GT_FATAL (g_participant2, 0);
}

static void spdp_dispose_fini (void)
{
  CU_ASSERT_EQ (dds_delete (g_domain1), DDS_RETCODE_OK);
  CU_ASSERT_EQ (dds_delete (g_domain2), DDS_RETCODE_OK);
  dds_set_trace_sink (NULL, NULL);
  ddsrt_mutex_destroy (&g_log_lock);
}

static struct ddsi_domaingv *get_gv (dds_entity_t pp)
{
  struct dds_entity *e;
  CU_ASSERT_EQ_FATAL (dds_entity_pin (pp, &e), 0);
  struct ddsi_domaingv *gv = &e->m_domain->gv;
  dds_entity_unpin (e);
  return gv;
}

static ddsi_guid_t get_pp_guid (dds_entity_t pp)
{
  struct dds_entity *e;
  CU_ASSERT_EQ_FATAL (dds_entity_pin (pp, &e), 0);
  ddsi_guid_t guid = e->m_guid;
  dds_entity_unpin (e);
  return guid;
}

/* proxy participant exists in gv and has completed authentication with a local participant */
static bool proxypp_authenticated (struct ddsi_domaingv *gv, const ddsi_guid_t *guid)
{
  bool auth = false;
  ddsi_thread_state_awake (ddsi_lookup_thread_state (), gv);
  struct ddsi_proxy_participant *proxypp = ddsi_entidx_lookup_proxy_participant_guid (gv->entity_index, guid);
  if (proxypp && proxypp->sec_attr)
  {
    ddsrt_mutex_lock (&proxypp->sec_attr->lock);
    auth = !ddsrt_avl_is_empty (&proxypp->sec_attr->participants);
    ddsrt_mutex_unlock (&proxypp->sec_attr->lock);
  }
  ddsi_thread_state_asleep (ddsi_lookup_thread_state ());
  return auth;
}

static bool proxypp_exists (struct ddsi_domaingv *gv, const ddsi_guid_t *guid)
{
  ddsi_thread_state_awake (ddsi_lookup_thread_state (), gv);
  bool exists = ddsi_entidx_lookup_proxy_participant_guid (gv->entity_index, guid) != NULL;
  ddsi_thread_state_asleep (ddsi_lookup_thread_state ());
  return exists;
}

static void put_be32 (unsigned char *p, uint32_t v)
{
  p[0] = (unsigned char) (v >> 24); p[1] = (unsigned char) (v >> 16);
  p[2] = (unsigned char) (v >> 8); p[3] = (unsigned char) v;
}

static void put_le16 (unsigned char *p, uint16_t v)
{
  p[0] = (unsigned char) v; p[1] = (unsigned char) (v >> 8);
}

static void put_le32 (unsigned char *p, uint32_t v)
{
  p[0] = (unsigned char) v; p[1] = (unsigned char) (v >> 8);
  p[2] = (unsigned char) (v >> 16); p[3] = (unsigned char) (v >> 24);
}

/* Build a plaintext RTPS message as an off-path attacker would: RTPS header with
   the victim's GUID prefix as source, followed by a single DATA submessage from
   writer_id carrying an SPDP dispose+unregister for the victim participant. */
static size_t make_spoofed_spdp_dispose (unsigned char *buf, const ddsi_guid_t *victim, uint32_t writer_id, uint32_t reader_id, uint32_t seq)
{
  unsigned char *p = buf;
  memcpy (p, "RTPS", 4); p += 4;
  *p++ = 2; *p++ = 1;          /* protocol version 2.1 */
  *p++ = 0x01; *p++ = 0x10;    /* vendor: Eclipse Cyclone DDS */
  for (int i = 0; i < 3; i++, p += 4)
    put_be32 (p, victim->prefix.u[i]);

  *p++ = 0x15;                 /* DATA */
  *p++ = 0x01 | 0x02 | 0x04;   /* little-endian, inline QoS, data */
  unsigned char *octets_to_next = p; p += 2;
  unsigned char *body = p;
  put_le16 (p, 0); p += 2;     /* extra flags */
  put_le16 (p, 16); p += 2;    /* octetsToInlineQos */
  put_be32 (p, reader_id); p += 4;
  put_be32 (p, writer_id); p += 4;
  put_le32 (p, 0); p += 4;     /* writerSN high */
  put_le32 (p, seq); p += 4;   /* writerSN low */

  /* inline QoS: PID_STATUSINFO = dispose | unregister, sentinel */
  put_le16 (p, 0x71); put_le16 (p + 2, 4); p += 4;
  put_be32 (p, 3); p += 4;
  put_le16 (p, 0x01); put_le16 (p + 2, 0); p += 4;

  /* serialized payload: PL_CDR_LE { PID_PARTICIPANT_GUID = victim, sentinel } */
  *p++ = 0x00; *p++ = 0x03; *p++ = 0x00; *p++ = 0x00;
  put_le16 (p, 0x50); put_le16 (p + 2, 16); p += 4;
  for (int i = 0; i < 3; i++, p += 4)
    put_be32 (p, victim->prefix.u[i]);
  put_be32 (p, victim->entityid.u); p += 4;
  put_le16 (p, 0x01); put_le16 (p + 2, 0); p += 4;

  put_le16 (octets_to_next, (uint16_t) (p - body));
  return (size_t) (p - buf);
}

/* Send the message as a plain UDP datagram to the unicast discovery locator of gv */
static void send_udp_to_gv (struct ddsi_domaingv *gv, const unsigned char *buf, size_t len)
{
  const ddsi_locator_t *loc = &gv->loc_meta_uc;
  CU_ASSERT_EQ_FATAL (loc->kind, DDSI_LOCATOR_KIND_UDPv4);
  struct sockaddr_in sa;
  memset (&sa, 0, sizeof (sa));
  sa.sin_family = AF_INET;
  sa.sin_port = ddsrt_toBE2u ((uint16_t) loc->port);
  memcpy (&sa.sin_addr, loc->address + 12, 4);

  ddsrt_socket_t sock;
  CU_ASSERT_EQ_FATAL (ddsrt_socket (&sock, AF_INET, SOCK_DGRAM, 0), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (ddsrt_connect (sock, (struct sockaddr *) &sa, sizeof (sa)), DDS_RETCODE_OK);
  size_t sent = 0;
  CU_ASSERT_EQ_FATAL (ddsrt_send (sock, buf, len, 0, &sent), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (sent, len);
  ddsrt_close (sock);
}

/* Sets up two participants that authenticate each other and returns once the
   participant in domain 1 considers the one in domain 2 authenticated. */
static void wait_for_authentication (struct ddsi_domaingv **gv1, ddsi_guid_t *victim)
{
  *gv1 = get_gv (g_participant1);
  *victim = get_pp_guid (g_participant2);
  ddsrt_mutex_lock (&g_log_lock);
  (void) snprintf (g_victim_guid_str, sizeof (g_victim_guid_str), "%"PRIx32":%"PRIx32":%"PRIx32":%"PRIx32, PGUID (*victim));
  ddsrt_mutex_unlock (&g_log_lock);

  dds_time_t tend = dds_time () + DDS_SECS (10);
  while (!proxypp_authenticated (*gv1, victim) && dds_time () < tend)
    dds_sleepfor (DDS_MSECS (20));
  CU_ASSERT_FATAL (proxypp_authenticated (*gv1, victim));
}

/* Sends one spoofed dispose and returns whether the victim proxy participant
   disappeared; *not_allowed is the number of times the SPDP dispose handler
   refused the deletion (0 if the packet was dropped on receipt) */
static bool send_spoof_and_check_deleted (struct ddsi_domaingv *gv1, const ddsi_guid_t *victim, uint32_t writer_id, uint32_t reader_id, uint32_t seq, int *not_allowed)
{
  unsigned char buf[256];
  reset_log_counters ();
  const size_t len = make_spoofed_spdp_dispose (buf, victim, writer_id, reader_id, seq);
  send_udp_to_gv (gv1, buf, len);

  /* Deletion is immediate once the sample is processed, the peer re-announcing
     itself takes much longer than this, so polling for a short while suffices */
  bool gone = false, refused = false;
  dds_time_t tend = dds_time () + DDS_SECS (2);
  while (!gone && !refused && dds_time () < tend)
  {
    dds_sleepfor (DDS_MSECS (10));
    gone = !proxypp_exists (gv1, victim);
    ddsrt_mutex_lock (&g_log_lock);
    refused = (g_log_not_allowed > 0);
    ddsrt_mutex_unlock (&g_log_lock);
  }
  dds_sleepfor (DDS_MSECS (100));
  gone = !proxypp_exists (gv1, victim);
  ddsrt_mutex_lock (&g_log_lock);
  *not_allowed = g_log_not_allowed;
  ddsrt_mutex_unlock (&g_log_lock);
  return gone;
}

/* GHSA-hpmg-7297-v3hq: with discovery protection NONE, a single plaintext SPDP
   dispose that spoofs the secure SPDP writer entity id (0xff0101c2) must not be
   able to delete an authenticated proxy participant. */
CU_Test(ddssec_spdp_dispose, spoofed_secure_writer_discovery_unprotected, .timeout = 30)
{
  spdp_dispose_init (PK_N);
  struct ddsi_domaingv *gv1;
  ddsi_guid_t victim;
  wait_for_authentication (&gv1, &victim);

  int not_allowed;
  bool gone;

  /* Control: the same dispose from the regular SPDP writer reaches the handler
     and is refused because the proxy participant is authenticated. */
  gone = send_spoof_and_check_deleted (gv1, &victim, DDSI_ENTITYID_SPDP_BUILTIN_PARTICIPANT_WRITER, DDSI_ENTITYID_SPDP_BUILTIN_PARTICIPANT_READER, 0x7fff0000, &not_allowed);
  printf ("spoofed dispose from SPDP writer: handler refused %d, proxy participant %s\n", not_allowed, gone ? "DELETED" : "present");
  CU_ASSERT_EQ (not_allowed, 1);
  CU_ASSERT_FATAL (!gone);

  /* Attack: claim to be the secure SPDP writer */
  gone = send_spoof_and_check_deleted (gv1, &victim, DDSI_ENTITYID_SPDP_RELIABLE_BUILTIN_PARTICIPANT_SECURE_WRITER, DDSI_ENTITYID_SPDP_RELIABLE_BUILTIN_PARTICIPANT_SECURE_READER, 0x7fff0001, &not_allowed);
  printf ("spoofed dispose from secure SPDP writer: handler refused %d, proxy participant %s\n", not_allowed, gone ? "DELETED" : "present");
  CU_ASSERT_EQ (not_allowed, 1);
  CU_ASSERT (!gone);
  CU_ASSERT (proxypp_authenticated (gv1, &victim));

  spdp_dispose_fini ();
}

/* With discovery protection enabled, the secure SPDP proxy writer is
   submessage-protected and the plaintext spoof must be dropped on receipt. */
CU_Test(ddssec_spdp_dispose, spoofed_secure_writer_discovery_protected, .timeout = 30)
{
  spdp_dispose_init (PK_E);
  struct ddsi_domaingv *gv1;
  ddsi_guid_t victim;
  wait_for_authentication (&gv1, &victim);

  int not_allowed;
  bool gone = send_spoof_and_check_deleted (gv1, &victim, DDSI_ENTITYID_SPDP_RELIABLE_BUILTIN_PARTICIPANT_SECURE_WRITER, DDSI_ENTITYID_SPDP_RELIABLE_BUILTIN_PARTICIPANT_SECURE_READER, 0x7fff0001, &not_allowed);
  printf ("spoofed dispose from secure SPDP writer: handler refused %d, proxy participant %s\n", not_allowed, gone ? "DELETED" : "present");
  CU_ASSERT_EQ (not_allowed, 0);
  CU_ASSERT (!gone);
  CU_ASSERT (proxypp_authenticated (gv1, &victim));

  /* A dispose that really was received through the protected secure SPDP proxy
     writer of the participant (other vendors use it) is still honoured; when it
     was not received through that proxy writer, or the writer belongs to some
     other participant, it is not. */
  const ddsi_guid_t pwr_guid = { .prefix = victim.prefix, .entityid = { DDSI_ENTITYID_SPDP_RELIABLE_BUILTIN_PARTICIPANT_SECURE_WRITER } };
  ddsi_guid_t foreign_pwr_guid = pwr_guid;
  foreign_pwr_guid.prefix.u[0] ^= 1;
  ddsi_thread_state_awake (ddsi_lookup_thread_state (), gv1);
  const struct ddsi_proxy_writer *pwr = ddsi_entidx_lookup_proxy_writer_guid (gv1->entity_index, &pwr_guid);
  CU_ASSERT_FATAL (pwr != NULL);
  CU_ASSERT (pwr->c.security_info.security_attributes & DDSI_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_PROTECTED);
  CU_ASSERT (ddsi_is_proxy_participant_deletion_allowed (gv1, &victim, &pwr_guid, pwr));
  CU_ASSERT (!ddsi_is_proxy_participant_deletion_allowed (gv1, &victim, &pwr_guid, NULL));
  CU_ASSERT (!ddsi_is_proxy_participant_deletion_allowed (gv1, &victim, &foreign_pwr_guid, NULL));
  ddsi_thread_state_asleep (ddsi_lookup_thread_state ());

  spdp_dispose_fini ();
}
