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

/* Sends participant crypto tokens from participant "attacker" in gv to the remote
   participant "victim" over the volatile secure channel (so authenticated as coming
   from the attacker), but with a message identity claiming the message originates
   from participant "claimed". The tokens are the attacker's own valid tokens for the
   victim. */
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
  CU_ASSERT_FATAL (tokens._length > 0);
  ddsi_dataholderseq_t tholder;
  ddsi_omg_shallow_copyout_DataHolderSeq (&tholder, &tokens);

  struct ddsi_writer *wr;
  CU_ASSERT_FATAL (ddsi_get_builtin_writer (pp, DDSI_ENTITYID_P2P_BUILTIN_PARTICIPANT_VOLATILE_SECURE_WRITER, &wr) == DDS_RETCODE_OK && wr != NULL);
  ddsi_guid_t prd_guid = { .prefix = victim->prefix, .entityid.u = DDSI_ENTITYID_P2P_BUILTIN_PARTICIPANT_VOLATILE_SECURE_READER };
  struct ddsi_proxy_reader *prd = ddsi_entidx_lookup_proxy_reader_guid (gv->entity_index, &prd_guid);
  CU_ASSERT_FATAL (prd != NULL);

  const ddsi_guid_t nullguid = { .prefix = { .u = { 0, 0, 0 } }, .entityid = { .u = 0 } };
  struct ddsi_participant_generic_message pmg;
  ddsrt_mutex_lock (&wr->e.lock);
  const ddsi_seqno_t seq = ++wr->seq;
  ddsi_participant_generic_message_init (&pmg, &wr->e.guid, seq, victim, &nullguid, &nullguid, GMCLASSID_SECURITY_PARTICIPANT_CRYPTO_TOKENS, &tholder, NULL);
  pmg.message_identity.source_guid.prefix = claimed->prefix;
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
  CU_ASSERT_FATAL (kx->return_crypto_tokens (kx, &tokens, &exception));
  ddsi_thread_state_asleep (thrst);
}

/* An authenticated participant must not be able to install crypto tokens on behalf of
   another participant by claiming to be that participant in the message identity of a
   participant volatile secure message: doing so would replace the keys the receiver
   uses for the claimed participant. */
CU_Test(ddssec_crypto_token_sender, spoofed_participant_tokens, .timeout = 60)
{
  char *gov_topic_rule = get_governance_topic_rule ("*", false, false, false, false, PK_N, BPK_N);
  char *gov_config_signed = get_governance_config (false, true, PK_N, PK_N, PK_E, gov_topic_rule, false);
  struct kvp config_vars[] = {
    { "GOVERNANCE_DATA", gov_config_signed, 1 },
    { NULL, NULL, 0 }
  };
  char *conf = ddsrt_expand_vars_sh (config, &expand_lookup_vars_env, config_vars);
  CU_ASSERT_EQ_FATAL (expand_lookup_unmatched (config_vars), 0);
  const dds_entity_t dom1 = dds_create_domain (DDS_DOMAINID1, conf);
  CU_ASSERT_GT_FATAL (dom1, 0);
  const dds_entity_t dom2 = dds_create_domain (DDS_DOMAINID2, conf);
  CU_ASSERT_GT_FATAL (dom2, 0);
  ddsrt_free (conf);
  ddsrt_free (gov_config_signed);
  ddsrt_free (gov_topic_rule);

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
