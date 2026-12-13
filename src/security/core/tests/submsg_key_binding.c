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
#include "dds/ddsi/ddsi_thread.h"
#include "dds/ddsi/ddsi_endpoint.h"
#include "dds/security/dds_security_api.h"
#include "dds/security/core/dds_security_utils.h"
#include "ddsi__endpoint_match.h"
#include "ddsi__security_omg.h"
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

static unsigned char *put_be32 (unsigned char *p, uint32_t v)
{
  p[0] = (unsigned char) (v >> 24); p[1] = (unsigned char) (v >> 16);
  p[2] = (unsigned char) (v >> 8); p[3] = (unsigned char) v;
  return p + 4;
}

static unsigned char *put_le16 (unsigned char *p, uint16_t v)
{
  p[0] = (unsigned char) v; p[1] = (unsigned char) (v >> 8);
  return p + 2;
}

static unsigned char *put_le32 (unsigned char *p, uint32_t v)
{
  p[0] = (unsigned char) v; p[1] = (unsigned char) (v >> 8);
  p[2] = (unsigned char) (v >> 16); p[3] = (unsigned char) (v >> 24);
  return p + 4;
}

static unsigned char *put_prefix (unsigned char *p, const ddsi_guid_prefix_t *prefix)
{
  for (int i = 0; i < 3; i++)
    p = put_be32 (p, prefix->u[i]);
  return p;
}

/* Plain DATA submessage from wrguid to rdguid carrying a SecurityCoreTests_Type1 sample */
static size_t make_data_submsg (unsigned char *buf, const ddsi_guid_t *wrguid, const ddsi_guid_t *rdguid, uint32_t seq, int32_t id, int32_t value)
{
  unsigned char *p = buf;
  *p++ = 0x15;                 /* DATA */
  *p++ = 0x01 | 0x04;          /* little-endian, data */
  unsigned char *octets_to_next = p; p += 2;
  unsigned char *body = p;
  p = put_le16 (p, 0);         /* extra flags */
  p = put_le16 (p, 16);        /* octetsToInlineQos */
  p = put_be32 (p, rdguid ? rdguid->entityid.u : 0);
  p = put_be32 (p, wrguid->entityid.u);
  p = put_le32 (p, 0);         /* writerSN high */
  p = put_le32 (p, seq);       /* writerSN low */
  *p++ = 0x00; *p++ = 0x01; *p++ = 0x00; *p++ = 0x00; /* CDR_LE */
  p = put_le32 (p, (uint32_t) id);
  p = put_le32 (p, (uint32_t) value);
  put_le16 (octets_to_next, (uint16_t) (p - body));
  return (size_t) (p - buf);
}

/* Protects the submessage using the submessage protection keys of the writer with
   key_wrguid (as anyone receiving data from that writer could) and sends it in an
   RTPS message from the writer's participant to dst_gv. */
static void encode_and_send (struct ddsi_domaingv *gv, const ddsi_guid_t *key_wrguid, struct ddsi_domaingv *dst_gv, const unsigned char *submsg, size_t submsg_len)
{
  struct ddsi_thread_state * const thrst = ddsi_lookup_thread_state ();
  ddsi_thread_state_awake (thrst, gv);
  struct ddsi_writer *wr = ddsi_entidx_lookup_writer_guid (gv->entity_index, key_wrguid);
  CU_ASSERT_FATAL (wr != NULL && wr->sec_attr != NULL);
  dds_security_crypto_transform *xf = ddsi_omg_participant_get_cryptography (wr->c.pp)->crypto_transform;

  ddsrt_mutex_lock (&wr->e.lock);
  DDS_Security_DatareaderCryptoHandleSeq hdls = { 0, 0, NULL };
  hdls._buffer = DDS_Security_DatareaderCryptoHandleSeq_allocbuf (wr->num_readers);
  hdls._maximum = wr->num_readers;
  ddsrt_avl_iter_t it;
  for (struct ddsi_wr_prd_match *m = ddsrt_avl_iter_first (&ddsi_wr_readers_treedef, &wr->readers, &it); m; m = ddsrt_avl_iter_next (&it))
    if (m->crypto_handle)
      hdls._buffer[hdls._length++] = m->crypto_handle;
  const DDS_Security_DatawriterCryptoHandle wr_crypto = wr->sec_attr->crypto_handle;
  ddsrt_mutex_unlock (&wr->e.lock);
  CU_ASSERT_FATAL (hdls._length > 0);

  DDS_Security_SecurityException ex = DDS_SECURITY_EXCEPTION_INIT;
  DDS_Security_OctetSeq encoded = { 0, 0, NULL };
  DDS_Security_OctetSeq plain = { ._length = (uint32_t) submsg_len, ._maximum = (uint32_t) submsg_len, ._buffer = (DDS_Security_octet *) submsg };
  int32_t idx = 0;
  bool ok = true;
  while (ok && idx < (int32_t) hdls._length)
  {
    ok = xf->encode_datawriter_submessage (xf, &encoded, &plain, wr_crypto, &hdls, &idx, &ex);
    plain._buffer = NULL; plain._length = plain._maximum = 0;
  }
  CU_ASSERT_FATAL (ok);
  DDS_Security_DatareaderCryptoHandleSeq_freebuf (&hdls);

  unsigned char *msg = ddsrt_malloc (20 + encoded._length);
  unsigned char *p = msg;
  memcpy (p, "RTPS", 4); p += 4;
  *p++ = 2; *p++ = 5;          /* protocol version 2.5 */
  *p++ = 0x01; *p++ = 0x10;    /* vendor: Eclipse Cyclone DDS */
  p = put_prefix (p, &wr->e.guid.prefix);
  memcpy (p, encoded._buffer, encoded._length);
  const size_t msglen = 20 + encoded._length;
  DDS_Security_OctetSeq_deinit (&encoded);
  ddsi_thread_state_asleep (thrst);

  send_rtps_message (gv, dst_gv, msg, msglen);
  ddsrt_free (msg);
}

static bool take_value (dds_entity_t rd, int32_t value, dds_instance_handle_t *publication_handle)
{
  SecurityCoreTests_Type1 sample;
  void *samples[] = { &sample };
  dds_sample_info_t info;
  bool found = false;
  while (dds_take (rd, samples, &info, 1, 1) > 0)
  {
    if (info.valid_data && sample.value == value)
    {
      found = true;
      if (publication_handle)
        *publication_handle = info.publication_handle;
    }
  }
  return found;
}

/* The keys used for protecting a submessage must be those of the endpoint the
   submessage is from: receivers of one writer's data know that writer's keys, and
   must not be able to use them to forge submessages from another writer of the same
   participant. */
CU_Test(ddssec_submsg_key_binding, other_writer_key, .timeout = 60)
{
  char *gov_topic_rule = get_governance_topic_rule ("*", false, false, false, false, PK_E, BPK_N);
  char *gov_config_signed = get_governance_config (false, true, PK_N, PK_N, PK_N, gov_topic_rule, false);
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

  // subscriber V in domain 1, publisher S with writers on a "low" and a "high" topic in domain 2
  const dds_entity_t pp_v = dds_create_participant (DDS_DOMAINID1, NULL, NULL);
  CU_ASSERT_GT_FATAL (pp_v, 0);
  const dds_entity_t pp_s = dds_create_participant (DDS_DOMAINID2, NULL, NULL);
  CU_ASSERT_GT_FATAL (pp_s, 0);

  char topic_name_low[100], topic_name_high[100];
  create_topic_name ("ddssec_submsg_key_binding_low_", 1, topic_name_low, sizeof (topic_name_low));
  create_topic_name ("ddssec_submsg_key_binding_high_", 1, topic_name_high, sizeof (topic_name_high));
  dds_qos_t *qos = dds_create_qos ();
  dds_qset_reliability (qos, DDS_RELIABILITY_BEST_EFFORT, 0);
  const dds_entity_t tp_v_low = dds_create_topic (pp_v, &SecurityCoreTests_Type1_desc, topic_name_low, NULL, NULL);
  const dds_entity_t tp_v_high = dds_create_topic (pp_v, &SecurityCoreTests_Type1_desc, topic_name_high, NULL, NULL);
  const dds_entity_t tp_s_low = dds_create_topic (pp_s, &SecurityCoreTests_Type1_desc, topic_name_low, NULL, NULL);
  const dds_entity_t tp_s_high = dds_create_topic (pp_s, &SecurityCoreTests_Type1_desc, topic_name_high, NULL, NULL);
  CU_ASSERT_FATAL (tp_v_low > 0 && tp_v_high > 0 && tp_s_low > 0 && tp_s_high > 0);
  const dds_entity_t rd_low = dds_create_reader (pp_v, tp_v_low, qos, NULL);
  const dds_entity_t rd_high = dds_create_reader (pp_v, tp_v_high, qos, NULL);
  const dds_entity_t wr_low = dds_create_writer (pp_s, tp_s_low, qos, NULL);
  const dds_entity_t wr_high = dds_create_writer (pp_s, tp_s_high, qos, NULL);
  CU_ASSERT_FATAL (rd_low > 0 && rd_high > 0 && wr_low > 0 && wr_high > 0);
  dds_delete_qos (qos);

  sync_reader_to_writers (pp_v, rd_low, 1, dds_time () + DDS_SECS (10));
  sync_reader_to_writers (pp_v, rd_high, 1, dds_time () + DDS_SECS (10));

  // Wait until V accepts protected data from both writers: then the keys are in place
  const dds_entity_t wrs[] = { wr_low, wr_high }, rds[] = { rd_low, rd_high };
  for (int k = 0; k < 2; k++)
  {
    bool ok = false;
    dds_time_t tend = dds_time () + DDS_SECS (10);
    while (!ok && dds_time () < tend)
    {
      SecurityCoreTests_Type1 s = { .id = 1, .value = 1 };
      CU_ASSERT_EQ_FATAL (dds_write (wrs[k], &s), 0);
      dds_sleepfor (DDS_MSECS (50));
      ok = take_value (rds[k], 1, NULL);
    }
    CU_ASSERT_FATAL (ok);
  }

  struct ddsi_domaingv * const gv_v = get_gv (pp_v);
  struct ddsi_domaingv * const gv_s = get_gv (pp_s);
  const ddsi_guid_t guid_wr_low = get_guid (wr_low);
  const ddsi_guid_t guid_wr_high = get_guid (wr_high);

  // Control: a hand-crafted DATA from the low writer, protected with its keys, is accepted
  unsigned char buf[256];
  size_t len = make_data_submsg (buf, &guid_wr_low, NULL, 1000, 2, 2);
  bool ctrl_ok = false;
  dds_time_t tend = dds_time () + DDS_SECS (5);
  while (!ctrl_ok && dds_time () < tend)
  {
    encode_and_send (gv_s, &guid_wr_low, gv_v, buf, len);
    dds_sleepfor (DDS_MSECS (100));
    ctrl_ok = take_value (rd_low, 2, NULL);
  }
  CU_ASSERT_FATAL (ctrl_ok);

  // Attack: a DATA from the high writer, protected with the keys of the low writer
  len = make_data_submsg (buf, &guid_wr_high, NULL, 1000, 3, 3);
  bool forged = false;
  for (int i = 0; i < 5 && !forged; i++)
  {
    encode_and_send (gv_s, &guid_wr_low, gv_v, buf, len);
    dds_sleepfor (DDS_MSECS (100));
    forged = take_value (rd_high, 3, NULL);
  }
  CU_ASSERT (!forged);

  // Attack: a DATA protected with the keys of the low writer, from an entity id with
  // the low writer's key but the kind of a reader
  ddsi_guid_t guid_not_wr = guid_wr_low;
  guid_not_wr.entityid.u = (guid_not_wr.entityid.u & ~0xffu) | DDSI_ENTITYID_KIND_READER_WITH_KEY;
  len = make_data_submsg (buf, &guid_not_wr, NULL, 1001, 4, 4);
  for (int i = 0; i < 5; i++)
  {
    encode_and_send (gv_s, &guid_wr_low, gv_v, buf, len);
    dds_sleepfor (DDS_MSECS (100));
  }
  CU_ASSERT (!take_value (rd_low, 4, NULL));

  CU_ASSERT_EQ (dds_delete (dom1), DDS_RETCODE_OK);
  CU_ASSERT_EQ (dds_delete (dom2), DDS_RETCODE_OK);
}
