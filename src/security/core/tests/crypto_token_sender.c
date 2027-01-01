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
#include "CUnit/Theory.h"

#include "dds/ddsrt/heap.h"
#include "dds/ddsrt/string.h"
#include "dds/ddsi/ddsi_domaingv.h"
#include "dds/ddsi/ddsi_entity_index.h"
#include "dds/ddsi/ddsi_participant.h"
#include "dds/ddsi/ddsi_proxy_participant.h"
#include "dds/ddsi/ddsi_endpoint.h"
#include "dds/ddsi/ddsi_thread.h"
#include "dds/ddsi/ddsi_tkmap.h"
#include "dds/ddsi/ddsi_serdata.h"
#include "dds/security/dds_security_api.h"
#include "ddsi__security_omg.h"
#include "ddsi__security_msg.h"
#include "ddsi__security_util.h"
#include "ddsi__security_exchange.h"
#include "ddsi__transmit.h"
#include "ddsi__entity.h"
#include "ddsi__endpoint.h"
#include "ddsi__endpoint_match.h"
#include "dds__entity.h"

#include "common/config_env.h"
#include "common/test_identity.h"
#include "common/test_utils.h"
#include "common/security_config_test_utils.h"
#include "SecurityCoreTests.h"

static const char *config =
    "${CYCLONEDDS_URI}${CYCLONEDDS_URI:+,}"
    "<Domain id=\"any\">"
    "  <Discovery>"
    "    <ExternalDomainId>0</ExternalDomainId>"
    "    <Tag>\\${CYCLONEDDS_PID}</Tag>"
    "  </Discovery>"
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
#define DDS_DOMAINID3 2

static char *create_config (DDS_Security_ProtectionKind rtps_pk, DDS_Security_ProtectionKind metadata_pk)
{
  char *gov_topic_rule = get_governance_topic_rule ("*", false, false, false, false, metadata_pk, BPK_N);
  char *gov_config_signed = get_governance_config (false, true, PK_N, PK_N, rtps_pk, gov_topic_rule, false);
  struct kvp config_vars[] = {
    { "GOVERNANCE_DATA", gov_config_signed, 1 },
    { NULL, NULL, 0 }
  };
  char *conf = ddsrt_expand_vars_sh (config, &expand_lookup_vars_env, config_vars);
  CU_ASSERT_EQ_FATAL (expand_lookup_unmatched (config_vars), 0);
  ddsrt_free (gov_config_signed);
  ddsrt_free (gov_topic_rule);
  return conf;
}

static struct ddsi_domaingv *get_gv (dds_entity_t pp)
{
  struct dds_entity *e;
  CU_ASSERT_EQ_FATAL (dds_entity_pin (pp, &e), 0);
  struct ddsi_domaingv *gv = &e->m_domain->gv;
  dds_entity_unpin (e);
  return gv;
}

static ddsi_guid_t get_guid (dds_entity_t ent)
{
  dds_guid_t g;
  CU_ASSERT_EQ_FATAL (dds_get_guid (ent, &g), 0);
  ddsi_guid_t guid;
  memcpy (&guid, &g, sizeof (guid));
  return ddsi_ntoh_guid (guid);
}

static bool take_value (dds_entity_t rd, int32_t value)
{
  SecurityCoreTests_Type1 sample;
  void *samples[] = { &sample };
  dds_sample_info_t info;
  bool found = false;
  while (dds_take (rd, samples, &info, 1, 1) > 0)
  {
    if (info.valid_data && sample.value == value)
      found = true;
  }
  return found;
}

static bool write_and_receive (dds_entity_t wr, dds_entity_t rd, int32_t value, dds_duration_t timeout)
{
  bool ok = false;
  const dds_time_t tend = dds_time () + timeout;
  while (!ok && dds_time () < tend)
  {
    SecurityCoreTests_Type1 s = { .id = value, .value = value };
    CU_ASSERT_EQ_FATAL (dds_write (wr, &s), 0);
    dds_sleepfor (DDS_MSECS (50));
    ok = take_value (rd, value);
  }
  return ok;
}

/* Sends crypto tokens from local participant pp to the remote participant "victim" over
   the volatile secure channel (so authenticated as coming from pp), but with a message
   identity claiming the message originates from the participant with GUID prefix
   "claimed". Thread must be awake. */
static void send_crypto_tokens (struct ddsi_participant *pp, const ddsi_guid_t *victim, const ddsi_guid_prefix_t *claimed, const char *class_id, const ddsi_guid_t *dst_endpoint, const ddsi_guid_t *src_endpoint, const DDS_Security_DataHolderSeq *tokens)
{
  struct ddsi_domaingv * const gv = pp->e.gv;
  CU_ASSERT_FATAL (tokens->_length > 0);
  ddsi_dataholderseq_t tholder;
  ddsi_omg_shallow_copyout_DataHolderSeq (&tholder, tokens);

  struct ddsi_writer *wr;
  CU_ASSERT_FATAL (ddsi_get_builtin_writer (pp, DDSI_ENTITYID_P2P_BUILTIN_PARTICIPANT_VOLATILE_SECURE_WRITER, &wr) == DDS_RETCODE_OK && wr != NULL);
  ddsi_guid_t prd_guid = { .prefix = victim->prefix, .entityid.u = DDSI_ENTITYID_P2P_BUILTIN_PARTICIPANT_VOLATILE_SECURE_READER };
  struct ddsi_proxy_reader *prd = ddsi_entidx_lookup_proxy_reader_guid (gv->entity_index, &prd_guid);
  CU_ASSERT_FATAL (prd != NULL);

  struct ddsi_participant_generic_message pmg;
  ddsrt_mutex_lock (&wr->e.lock);
  const ddsi_seqno_t seq = ++wr->seq;
  ddsi_participant_generic_message_init (&pmg, &wr->e.guid, seq, victim, dst_endpoint, src_endpoint, class_id, &tholder, NULL);
  pmg.message_identity.source_guid.prefix = *claimed;
  struct ddsi_serdata *serdata;
  CU_ASSERT_EQ_FATAL (ddsi_serdata_from_sample_err (&serdata, wr->type, SDK_DATA, &pmg), DDS_RETCODE_OK);
  serdata->timestamp = ddsrt_time_wallclock ();
  struct ddsi_tkmap_instance *tk = ddsi_tkmap_lookup_instance_ref (gv->m_tkmap, serdata);
  const int r = ddsi_write_sample_p2p_wrlock_held (wr, seq, serdata, tk, prd);
  ddsrt_mutex_unlock (&wr->e.lock);
  ddsi_tkmap_instance_unref (gv->m_tkmap, tk);
  ddsi_serdata_unref (serdata);
  ddsi_participant_generic_message_deinit (&pmg);
  CU_ASSERT (r >= 0);
  ddsi_omg_shallow_free_ddsi_dataholderseq (&tholder);
}

/* Sends the participant crypto tokens of "attacker" in gv for the remote participant
   "victim" to that participant, claiming they are those of participant "claimed". */
static void send_spoofed_participant_tokens (struct ddsi_domaingv *gv, const ddsi_guid_t *attacker, const ddsi_guid_t *victim, const ddsi_guid_t *claimed)
{
  struct ddsi_thread_state * const thrst = ddsi_lookup_thread_state ();
  ddsi_thread_state_awake (thrst, gv);

  struct ddsi_participant *pp = ddsi_entidx_lookup_participant_guid (gv->entity_index, attacker);
  struct ddsi_proxy_participant *proxypp = ddsi_entidx_lookup_proxy_participant_guid (gv->entity_index, victim);
  CU_ASSERT_FATAL (pp != NULL && pp->sec_attr != NULL);
  CU_ASSERT_FATAL (proxypp != NULL && proxypp->sec_attr != NULL);

  dds_security_crypto_key_exchange *kx = ddsi_omg_participant_get_cryptography (pp)->crypto_key_exchange;
  DDS_Security_SecurityException exception = DDS_SECURITY_EXCEPTION_INIT;
  DDS_Security_ParticipantCryptoTokenSeq tokens = DDS_SECURITY_SEQUENCE_INIT;
  CU_ASSERT_FATAL (kx->create_local_participant_crypto_tokens (
      kx, &tokens, pp->sec_attr->crypto_handle, proxypp->sec_attr->crypto_handle, &exception));
  const ddsi_guid_t nullguid = { .prefix = { .u = { 0, 0, 0 } }, .entityid = { .u = 0 } };
  send_crypto_tokens (pp, victim, &claimed->prefix, GMCLASSID_SECURITY_PARTICIPANT_CRYPTO_TOKENS, &nullguid, &nullguid, &tokens);
  CU_ASSERT_FATAL (kx->return_crypto_tokens (kx, &tokens, &exception));
  ddsi_thread_state_asleep (thrst);
}

/* Sends the crypto tokens of writer/reader "attacker_ep" in gv for the remote reader/writer
   "victim_ep" to the latter, claiming they are those of endpoint "claimed_ep". The message
   identity is that of the attacker, or that of the claimed participant if spoof_identity. */
static void send_spoofed_endpoint_tokens (struct ddsi_domaingv *gv, bool writer_tokens, const ddsi_guid_t *attacker_ep, const ddsi_guid_t *victim_ep, const ddsi_guid_t *claimed_ep, bool spoof_identity)
{
  struct ddsi_thread_state * const thrst = ddsi_lookup_thread_state ();
  ddsi_thread_state_awake (thrst, gv);

  const ddsi_guid_t attacker = { .prefix = attacker_ep->prefix, .entityid.u = DDSI_ENTITYID_PARTICIPANT };
  const ddsi_guid_t victim = { .prefix = victim_ep->prefix, .entityid.u = DDSI_ENTITYID_PARTICIPANT };
  struct ddsi_participant *pp = ddsi_entidx_lookup_participant_guid (gv->entity_index, &attacker);
  CU_ASSERT_FATAL (pp != NULL);

  dds_security_crypto_key_exchange *kx = ddsi_omg_participant_get_cryptography (pp)->crypto_key_exchange;
  DDS_Security_SecurityException exception = DDS_SECURITY_EXCEPTION_INIT;
  DDS_Security_DataHolderSeq tokens = DDS_SECURITY_SEQUENCE_INIT;
  if (writer_tokens)
  {
    struct ddsi_writer *wr = ddsi_entidx_lookup_writer_guid (gv->entity_index, attacker_ep);
    CU_ASSERT_FATAL (wr != NULL);
    ddsrt_mutex_lock (&wr->e.lock);
    const struct ddsi_wr_prd_match *m = ddsrt_avl_lookup (&ddsi_wr_readers_treedef, &wr->readers, victim_ep);
    CU_ASSERT_FATAL (m != NULL);
    CU_ASSERT_FATAL (kx->create_local_datawriter_crypto_tokens (kx, &tokens, wr->sec_attr->crypto_handle, m->crypto_handle, &exception));
    ddsrt_mutex_unlock (&wr->e.lock);
  }
  else
  {
    struct ddsi_reader *rd = ddsi_entidx_lookup_reader_guid (gv->entity_index, attacker_ep);
    CU_ASSERT_FATAL (rd != NULL);
    ddsrt_mutex_lock (&rd->e.lock);
    const struct ddsi_rd_pwr_match *m = ddsrt_avl_lookup (&ddsi_rd_writers_treedef, &rd->writers, victim_ep);
    CU_ASSERT_FATAL (m != NULL);
    CU_ASSERT_FATAL (kx->create_local_datareader_crypto_tokens (kx, &tokens, rd->sec_attr->crypto_handle, m->crypto_handle, &exception));
    ddsrt_mutex_unlock (&rd->e.lock);
  }
  send_crypto_tokens (pp, &victim, spoof_identity ? &claimed_ep->prefix : &attacker.prefix,
      writer_tokens ? GMCLASSID_SECURITY_DATAWRITER_CRYPTO_TOKENS : GMCLASSID_SECURITY_DATAREADER_CRYPTO_TOKENS,
      victim_ep, claimed_ep, &tokens);
  CU_ASSERT_FATAL (kx->return_crypto_tokens (kx, &tokens, &exception));
  ddsi_thread_state_asleep (thrst);
}

/* An authenticated participant must not be able to install crypto tokens on behalf of
   another participant by claiming to be that participant in the message identity of a
   participant volatile secure message: doing so would replace the keys the receiver
   uses for the claimed participant. */
CU_Test(ddssec_crypto_token_sender, spoofed_participant_tokens, .timeout = 60)
{
  char *conf = create_config (PK_E, PK_N);
  const dds_entity_t dom1 = dds_create_domain (DDS_DOMAINID1, conf);
  CU_ASSERT_GT_FATAL (dom1, 0);
  const dds_entity_t dom2 = dds_create_domain (DDS_DOMAINID2, conf);
  CU_ASSERT_GT_FATAL (dom2, 0);
  ddsrt_free (conf);

  // victim V (subscriber) in domain 1, the legitimate publisher S and attacker A in domain 2
  const dds_entity_t pp_v = dds_create_participant (DDS_DOMAINID1, NULL, NULL);
  CU_ASSERT_GT_FATAL (pp_v, 0);
  const dds_entity_t pp_s = dds_create_participant (DDS_DOMAINID2, NULL, NULL);
  CU_ASSERT_GT_FATAL (pp_s, 0);
  const dds_entity_t pp_a = dds_create_participant (DDS_DOMAINID2, NULL, NULL);
  CU_ASSERT_GT_FATAL (pp_a, 0);

  char topic_name[100];
  create_topic_name ("ddssec_crypto_token_sender_", 1, topic_name, sizeof (topic_name));
  dds_qos_t *qos = dds_create_qos ();
  dds_qset_reliability (qos, DDS_RELIABILITY_BEST_EFFORT, 0);
  const dds_entity_t tp_v = dds_create_topic (pp_v, &SecurityCoreTests_Type1_desc, topic_name, NULL, NULL);
  const dds_entity_t tp_s = dds_create_topic (pp_s, &SecurityCoreTests_Type1_desc, topic_name, NULL, NULL);
  CU_ASSERT_FATAL (tp_v > 0 && tp_s > 0);
  const dds_entity_t rd = dds_create_reader (pp_v, tp_v, qos, NULL);
  const dds_entity_t wr_s = dds_create_writer (pp_s, tp_s, qos, NULL);
  CU_ASSERT_FATAL (rd > 0 && wr_s > 0);
  dds_delete_qos (qos);

  sync_reader_to_writers (pp_v, rd, 1, dds_time () + DDS_SECS (10));
  CU_ASSERT_FATAL (write_and_receive (wr_s, rd, 1, DDS_SECS (10)));

  struct ddsi_domaingv * const gv_a = get_gv (pp_a);
  const ddsi_guid_t guid_v = get_guid (pp_v);
  const ddsi_guid_t guid_s = get_guid (pp_s);
  const ddsi_guid_t guid_a = get_guid (pp_a);

  // Make sure A has completed the handshake with V, so that it can use the volatile
  // secure channel
  bool a_ready = false;
  dds_time_t tend = dds_time () + DDS_SECS (10);
  while (!a_ready && dds_time () < tend)
  {
    struct ddsi_thread_state * const thrst = ddsi_lookup_thread_state ();
    ddsi_thread_state_awake (thrst, gv_a);
    struct ddsi_participant *pp = ddsi_entidx_lookup_participant_guid (gv_a->entity_index, &guid_a);
    struct ddsi_writer *wr;
    if (pp != NULL && ddsi_get_builtin_writer (pp, DDSI_ENTITYID_P2P_BUILTIN_PARTICIPANT_VOLATILE_SECURE_WRITER, &wr) == DDS_RETCODE_OK && wr != NULL)
    {
      const ddsi_guid_t prd_guid = { .prefix = guid_v.prefix, .entityid.u = DDSI_ENTITYID_P2P_BUILTIN_PARTICIPANT_VOLATILE_SECURE_READER };
      ddsrt_mutex_lock (&wr->e.lock);
      a_ready = (ddsrt_avl_lookup (&ddsi_wr_readers_treedef, &wr->readers, &prd_guid) != NULL);
      ddsrt_mutex_unlock (&wr->e.lock);
    }
    ddsi_thread_state_asleep (thrst);
    if (!a_ready)
      dds_sleepfor (DDS_MSECS (50));
  }
  CU_ASSERT_FATAL (a_ready);
  dds_sleepfor (DDS_MSECS (500));

  // A sends its own keys to V, claiming they are S's keys
  send_spoofed_participant_tokens (gv_a, &guid_a, &guid_v, &guid_s);
  dds_sleepfor (DDS_MSECS (500));

  // V must still be able to receive data from S
  const bool still_ok = write_and_receive (wr_s, rd, 2, DDS_SECS (3));
  CU_ASSERT (still_ok);

  CU_ASSERT_EQ (dds_delete (dom1), DDS_RETCODE_OK);
  CU_ASSERT_EQ (dds_delete (dom2), DDS_RETCODE_OK);
}

static bool knows_proxy_endpoint (struct ddsi_domaingv *gv, bool writer, const ddsi_guid_t *guid)
{
  struct ddsi_thread_state * const thrst = ddsi_lookup_thread_state ();
  ddsi_thread_state_awake (thrst, gv);
  const bool found = writer ? ddsi_entidx_lookup_proxy_writer_guid (gv->entity_index, guid) != NULL : ddsi_entidx_lookup_proxy_reader_guid (gv->entity_index, guid) != NULL;
  ddsi_thread_state_asleep (thrst);
  return found;
}

static dds_return_t count_matches (dds_entity_t ep, bool writer)
{
  return writer ? dds_get_matched_subscriptions (ep, NULL, 0) : dds_get_matched_publications (ep, NULL, 0);
}

static bool wait_for_matches (dds_entity_t ep, bool writer, dds_return_t count)
{
  const dds_time_t tend = dds_time () + DDS_SECS (15);
  while (count_matches (ep, writer) != count && dds_time () < tend)
    dds_sleepfor (DDS_MSECS (10));
  return count_matches (ep, writer) == count;
}

static dds_entity_t create_endpoint (dds_entity_t pp, bool writer, const char *topic_name, const dds_qos_t *qos)
{
  const dds_entity_t tp = dds_create_topic (pp, &SecurityCoreTests_Type1_desc, topic_name, NULL, NULL);
  CU_ASSERT_GT_FATAL (tp, 0);
  const dds_entity_t ep = writer ? dds_create_writer (pp, tp, qos, NULL) : dds_create_reader (pp, tp, qos, NULL);
  CU_ASSERT_GT_FATAL (ep, 0);
  return ep;
}

/* Like spoofed_participant_tokens, but for the crypto tokens of a writer or a reader of
   another participant. Those are used only while the receiver is waiting for the tokens
   of that endpoint, and so the legitimate participant is made deaf and mute for a while
   to have the spoofed tokens arrive before the real ones. */
CU_TheoryDataPoints(ddssec_crypto_token_sender, spoofed_endpoint_tokens) = {
  CU_DataPoints(bool, true, true, false, false),  // writer or reader tokens
  CU_DataPoints(bool, false, true, false, true)   // message identity: attacker or claimed participant
};
CU_Theory((bool writer_tokens, bool spoof_identity), ddssec_crypto_token_sender, spoofed_endpoint_tokens, .timeout = 120)
{
  print_test_msg ("%s tokens, message identity of %s\n", writer_tokens ? "writer" : "reader", spoof_identity ? "claimed participant" : "attacker");

  // victim V, legitimate participant S and attacker A, S in a domain of its own so that
  // it can be made deaf and mute independently of A
  char *conf = create_config (PK_N, PK_E);
  const dds_entity_t dom_v = dds_create_domain (DDS_DOMAINID1, conf);
  const dds_entity_t dom_a = dds_create_domain (DDS_DOMAINID2, conf);
  const dds_entity_t dom_s = dds_create_domain (DDS_DOMAINID3, conf);
  CU_ASSERT_FATAL (dom_v > 0 && dom_a > 0 && dom_s > 0);
  ddsrt_free (conf);
  const dds_entity_t pp_v = dds_create_participant (DDS_DOMAINID1, NULL, NULL);
  const dds_entity_t pp_a = dds_create_participant (DDS_DOMAINID2, NULL, NULL);
  const dds_entity_t pp_s = dds_create_participant (DDS_DOMAINID3, NULL, NULL);
  CU_ASSERT_FATAL (pp_v > 0 && pp_a > 0 && pp_s > 0);

  char topic_name_ep[100], topic_name_sync[100];
  create_topic_name ("ddssec_crypto_token_sender_", 2, topic_name_ep, sizeof (topic_name_ep));
  dds_qos_t *qos = dds_create_qos ();
  dds_qset_reliability (qos, DDS_RELIABILITY_RELIABLE, DDS_SECS (10));
  const dds_entity_t ep_a = create_endpoint (pp_a, writer_tokens, topic_name_ep, qos);
  const dds_entity_t ep_s = create_endpoint (pp_s, writer_tokens, topic_name_ep, qos);
  const ddsi_guid_t guid_a = get_guid (ep_a);
  const ddsi_guid_t guid_s = get_guid (ep_s);

  // The security handshake of V and S must be complete and V must have discovered the
  // endpoint of S before S becomes deaf and mute, else V doesn't start waiting for the
  // tokens of that endpoint. Endpoints matching in both directions prove the former.
  create_topic_name ("ddssec_crypto_token_sender_", 3, topic_name_sync, sizeof (topic_name_sync));
  const dds_entity_t sync_v = create_endpoint (pp_v, false, topic_name_sync, qos);
  const dds_entity_t sync_s = create_endpoint (pp_s, true, topic_name_sync, qos);
  CU_ASSERT_FATAL (wait_for_matches (sync_v, false, 1));
  CU_ASSERT_FATAL (wait_for_matches (sync_s, true, 1));
  struct ddsi_domaingv * const gv_v = get_gv (pp_v);
  const dds_time_t tend = dds_time () + DDS_SECS (15);
  while (!knows_proxy_endpoint (gv_v, writer_tokens, &guid_s) && dds_time () < tend)
    dds_sleepfor (DDS_MSECS (10));
  CU_ASSERT_FATAL (knows_proxy_endpoint (gv_v, writer_tokens, &guid_s));
  CU_ASSERT_EQ_FATAL (dds_domain_set_deafmute (pp_s, true, true, DDS_INFINITY), DDS_RETCODE_OK);

  // V now matches the endpoint of A, but keeps waiting for the tokens of that of S
  const dds_entity_t ep_v = create_endpoint (pp_v, !writer_tokens, topic_name_ep, qos);
  dds_delete_qos (qos);
  const ddsi_guid_t guid_v = get_guid (ep_v);
  CU_ASSERT_FATAL (wait_for_matches (ep_v, !writer_tokens, 1));
  CU_ASSERT_FATAL (wait_for_matches (ep_a, writer_tokens, 1));

  // A sends its own keys to V, claiming they are those of the endpoint of S: V must not
  // use them, as that would complete the match
  send_spoofed_endpoint_tokens (get_gv (pp_a), writer_tokens, &guid_a, &guid_v, &guid_s, spoof_identity);
  dds_sleepfor (DDS_MSECS (500));
  CU_ASSERT_EQ (count_matches (ep_v, !writer_tokens), 1);

  // V must be able to communicate with S once S gets to send the real ones
  CU_ASSERT_EQ_FATAL (dds_domain_set_deafmute (pp_s, false, false, 0), DDS_RETCODE_OK);
  CU_ASSERT (wait_for_matches (ep_v, !writer_tokens, 2));
  CU_ASSERT (wait_for_matches (ep_s, writer_tokens, 1));
  const dds_entity_t wr = writer_tokens ? ep_s : ep_v;
  const dds_entity_t rd = writer_tokens ? ep_v : ep_s;
  CU_ASSERT (write_and_receive (wr, rd, 1, DDS_SECS (5)));
  CU_ASSERT_EQ (dds_wait_for_acks (wr, DDS_SECS (5)), DDS_RETCODE_OK);

  CU_ASSERT_EQ (dds_delete (dom_v), DDS_RETCODE_OK);
  CU_ASSERT_EQ (dds_delete (dom_a), DDS_RETCODE_OK);
  CU_ASSERT_EQ (dds_delete (dom_s), DDS_RETCODE_OK);
}
