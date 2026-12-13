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
#include "dds/ddsi/ddsi_serdata.h"
#include "dds/ddsi/ddsi_tkmap.h"
#include "dds/ddsi/ddsi_transmit.h"
#include "dds/ddsi/ddsi_xmsg.h"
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

/* Plaintext RTPS message from src_prefix, containing an INFO_SRC that claims the
   following submessages originate from infosrc_prefix, and a DATA submessage from
   wrguid to rdguid carrying a SecurityCoreTests_Type1 sample */
static size_t make_message (unsigned char *buf, const ddsi_guid_prefix_t *src_prefix, const ddsi_guid_prefix_t *infosrc_prefix, const ddsi_guid_t *wrguid, const ddsi_guid_t *rdguid, uint32_t seq, int32_t id, int32_t value)
{
  unsigned char *p = buf;
  memcpy (p, "RTPS", 4); p += 4;
  *p++ = 2; *p++ = 5;          /* protocol version 2.5 */
  *p++ = 0x01; *p++ = 0x10;    /* vendor: Eclipse Cyclone DDS */
  p = put_prefix (p, src_prefix);

  *p++ = 0x0c;                 /* INFO_SRC */
  *p++ = 0x01;                 /* little-endian */
  p = put_le16 (p, 20);
  p = put_le32 (p, 0);         /* unused */
  *p++ = 2; *p++ = 5;
  *p++ = 0x01; *p++ = 0x10;
  p = put_prefix (p, infosrc_prefix);

  *p++ = 0x15;                 /* DATA */
  *p++ = 0x01 | 0x04;          /* little-endian, data */
  unsigned char *octets_to_next = p; p += 2;
  unsigned char *body = p;
  p = put_le16 (p, 0);         /* extra flags */
  p = put_le16 (p, 16);        /* octetsToInlineQos */
  p = put_be32 (p, rdguid->entityid.u);
  p = put_be32 (p, wrguid->entityid.u);
  p = put_le32 (p, 0);         /* writerSN high */
  p = put_le32 (p, seq);       /* writerSN low */
  *p++ = 0x00; *p++ = 0x01; *p++ = 0x00; *p++ = 0x00; /* CDR_LE */
  p = put_le32 (p, (uint32_t) id);
  p = put_le32 (p, (uint32_t) value);
  put_le16 (octets_to_next, (uint16_t) (p - body));
  return (size_t) (p - buf);
}

/* Encrypts the message as participant pp in gv using its RTPS protection key
   (i.e., producing an SRTPS message that the receivers can authenticate as coming
   from pp) and sends it to dst_gv */
static void encode_and_send (struct ddsi_domaingv *gv, const ddsi_guid_t *ppguid, struct ddsi_domaingv *dst_gv, const unsigned char *buf, size_t len)
{
  struct ddsi_thread_state * const thrst = ddsi_lookup_thread_state ();
  ddsi_thread_state_awake (thrst, gv);
  struct ddsi_participant *pp = ddsi_entidx_lookup_participant_guid (gv->entity_index, ppguid);
  CU_ASSERT_FATAL (pp != NULL && pp->sec_attr != NULL);
  unsigned char *dst = NULL;
  size_t dstlen = 0;
  const bool ok = ddsi_omg_security_encode_rtps_message (gv, pp->sec_attr->crypto_handle, ppguid, buf, len, &dst, &dstlen, 0);
  ddsi_thread_state_asleep (thrst);
  CU_ASSERT_FATAL (ok);
  send_rtps_message (gv, dst_gv, dst, dstlen);
  ddsrt_free (dst);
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

/* With RTPS protection but no submessage protection, a participant must not be able
   to use an INFO_SRC inside its own SRTPS message to have the receiver attribute
   the submessages to another participant. */
CU_Test(ddssec_rtps_info_src, spoofed_info_src, .timeout = 60)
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

  // victim (subscriber) in domain 1, the legitimate publisher Q and attacker A in domain 2
  const dds_entity_t pp_v = dds_create_participant (DDS_DOMAINID1, NULL, NULL);
  CU_ASSERT_GT_FATAL (pp_v, 0);
  const dds_entity_t pp_q = dds_create_participant (DDS_DOMAINID2, NULL, NULL);
  CU_ASSERT_GT_FATAL (pp_q, 0);
  const dds_entity_t pp_a = dds_create_participant (DDS_DOMAINID2, NULL, NULL);
  CU_ASSERT_GT_FATAL (pp_a, 0);

  char topic_name[100];
  create_topic_name ("ddssec_rtps_info_src_", 1, topic_name, sizeof (topic_name));
  dds_qos_t *qos = dds_create_qos ();
  dds_qset_reliability (qos, DDS_RELIABILITY_BEST_EFFORT, 0);
  const dds_entity_t tp_v = dds_create_topic (pp_v, &SecurityCoreTests_Type1_desc, topic_name, NULL, NULL);
  const dds_entity_t tp_q = dds_create_topic (pp_q, &SecurityCoreTests_Type1_desc, topic_name, NULL, NULL);
  const dds_entity_t tp_a = dds_create_topic (pp_a, &SecurityCoreTests_Type1_desc, topic_name, NULL, NULL);
  CU_ASSERT_FATAL (tp_v > 0 && tp_q > 0 && tp_a > 0);
  const dds_entity_t rd = dds_create_reader (pp_v, tp_v, qos, NULL);
  const dds_entity_t wr_q = dds_create_writer (pp_q, tp_q, qos, NULL);
  const dds_entity_t wr_a = dds_create_writer (pp_a, tp_a, qos, NULL);
  CU_ASSERT_FATAL (rd > 0 && wr_q > 0 && wr_a > 0);
  dds_delete_qos (qos);

  sync_reader_to_writers (pp_v, rd, 2, dds_time () + DDS_SECS (10));

  // Wait until V accepts RTPS-protected data from A: then A's keys are in place
  bool a_ok = false;
  dds_time_t tend = dds_time () + DDS_SECS (10);
  while (!a_ok && dds_time () < tend)
  {
    SecurityCoreTests_Type1 s = { .id = 1, .value = 1 };
    CU_ASSERT_EQ_FATAL (dds_write (wr_a, &s), 0);
    dds_sleepfor (DDS_MSECS (50));
    a_ok = take_value (rd, 1, NULL);
  }
  CU_ASSERT_FATAL (a_ok);

  struct ddsi_domaingv * const gv_v = get_gv (pp_v);
  struct ddsi_domaingv * const gv_a = get_gv (pp_a);
  const ddsi_guid_t guid_a = get_guid (pp_a);
  const ddsi_guid_t guid_q = get_guid (pp_q);
  const ddsi_guid_t guid_wr_a = get_guid (wr_a);
  const ddsi_guid_t guid_wr_q = get_guid (wr_q);
  const ddsi_guid_t guid_rd = get_guid (rd);

  // Control: a hand-crafted message with an INFO_SRC matching the sender, for A's own
  // writer, is accepted
  unsigned char buf[256];
  size_t len = make_message (buf, &guid_a.prefix, &guid_a.prefix, &guid_wr_a, &guid_rd, 1000, 2, 2);
  bool ctrl_ok = false;
  tend = dds_time () + DDS_SECS (5);
  while (!ctrl_ok && dds_time () < tend)
  {
    encode_and_send (gv_a, &guid_a, gv_v, buf, len);
    dds_sleepfor (DDS_MSECS (100));
    ctrl_ok = take_value (rd, 2, NULL);
  }
  CU_ASSERT_FATAL (ctrl_ok);

  // Attack: A sends a message protected with its own key, in which an INFO_SRC
  // claims the DATA submessage is from Q's writer
  len = make_message (buf, &guid_a.prefix, &guid_q.prefix, &guid_wr_q, &guid_rd, 1000, 3, 3);
  bool spoofed = false;
  dds_instance_handle_t ph = 0;
  for (int i = 0; i < 5 && !spoofed; i++)
  {
    encode_and_send (gv_a, &guid_a, gv_v, buf, len);
    dds_sleepfor (DDS_MSECS (100));
    spoofed = take_value (rd, 3, &ph);
  }
  if (spoofed)
    printf ("spoofed sample accepted from publication %"PRIx64"\n", ph);
  CU_ASSERT (!spoofed);

  CU_ASSERT_EQ (dds_delete (dom1), DDS_RETCODE_OK);
  CU_ASSERT_EQ (dds_delete (dom2), DDS_RETCODE_OK);
}

static void write_packed (struct ddsi_domaingv *gv, struct ddsi_xpack *xp, const ddsi_guid_t *guid, int32_t value)
{
  struct ddsi_thread_state * const thrst = ddsi_lookup_thread_state ();
  const SecurityCoreTests_Type1 s = { .id = value, .value = value };
  ddsi_thread_state_awake (thrst, gv);
  struct ddsi_writer *wr = ddsi_entidx_lookup_writer_guid (gv->entity_index, guid);
  CU_ASSERT_FATAL (wr != NULL);
  struct ddsi_serdata *serdata = ddsi_serdata_from_sample (wr->type, SDK_DATA, &s);
  CU_ASSERT_FATAL (serdata != NULL);
  serdata->timestamp = ddsrt_time_wallclock ();
  struct ddsi_tkmap_instance *tk = ddsi_tkmap_lookup_instance_ref (gv->m_tkmap, serdata);
  CU_ASSERT_GEQ (ddsi_write_sample_gc (thrst, xp, wr, serdata, tk), 0);
  ddsi_tkmap_instance_unref (gv->m_tkmap, tk);
  ddsi_thread_state_asleep (thrst);
}

/* Messages of different local participants must not be combined in one RTPS-protected
   message: it is protected with the keys of only one of them, and so the receiver can't
   accept the submessages of the other. */
CU_Test(ddssec_rtps_info_src, multiple_local_participants, .timeout = 60)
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
  const dds_entity_t dom2 = dds_create_domain (DDS_DOMAINID2, conf);
  CU_ASSERT_FATAL (dom1 > 0 && dom2 > 0);
  ddsrt_free (conf);
  ddsrt_free (gov_config_signed);
  ddsrt_free (gov_topic_rule);

  char topic_name[100];
  create_topic_name ("ddssec_rtps_info_src_", 2, topic_name, sizeof (topic_name));
  dds_qos_t *qos = dds_create_qos ();
  dds_qset_reliability (qos, DDS_RELIABILITY_BEST_EFFORT, 0);
  dds_qset_history (qos, DDS_HISTORY_KEEP_ALL, 0);
  const dds_entity_t pp_rd = dds_create_participant (DDS_DOMAINID1, NULL, NULL);
  CU_ASSERT_GT_FATAL (pp_rd, 0);
  const dds_entity_t tp_rd = dds_create_topic (pp_rd, &SecurityCoreTests_Type1_desc, topic_name, NULL, NULL);
  CU_ASSERT_GT_FATAL (tp_rd, 0);
  const dds_entity_t rd = dds_create_reader (pp_rd, tp_rd, qos, NULL);
  CU_ASSERT_GT_FATAL (rd, 0);
  dds_entity_t pp[2], wr[2];
  ddsi_guid_t wrguid[2];
  for (int i = 0; i < 2; i++)
  {
    pp[i] = dds_create_participant (DDS_DOMAINID2, NULL, NULL);
    CU_ASSERT_GT_FATAL (pp[i], 0);
    const dds_entity_t tp = dds_create_topic (pp[i], &SecurityCoreTests_Type1_desc, topic_name, NULL, NULL);
    CU_ASSERT_GT_FATAL (tp, 0);
    wr[i] = dds_create_writer (pp[i], tp, qos, NULL);
    CU_ASSERT_GT_FATAL (wr[i], 0);
    wrguid[i] = get_guid (wr[i]);
  }
  dds_delete_qos (qos);

  // Both writers must be able to reach the reader on their own
  sync_reader_to_writers (pp_rd, rd, 2, dds_time () + DDS_SECS (10));
  for (int i = 0; i < 2; i++)
  {
    sync_writer_to_readers (pp[i], wr[i], 1, dds_time () + DDS_SECS (10));
    bool ok = false;
    const dds_time_t tend = dds_time () + DDS_SECS (10);
    while (!ok && dds_time () < tend)
    {
      const SecurityCoreTests_Type1 s = { .id = 1, .value = 1 };
      CU_ASSERT_EQ_FATAL (dds_write (wr[i], &s), 0);
      dds_sleepfor (DDS_MSECS (50));
      ok = take_value (rd, 1, NULL);
    }
    CU_ASSERT_FATAL (ok);
  }

  // Offer data of both writers to the packer at once: all of it must arrive. Best-effort
  // data may get lost, so allow for some retries.
  struct ddsi_domaingv * const gv = get_gv (pp[0]);
  bool received[2] = { false, false };
  for (int n = 0; n < 20 && !(received[0] && received[1]); n++)
  {
    struct ddsi_thread_state * const thrst = ddsi_lookup_thread_state ();
    ddsi_thread_state_awake (thrst, gv);
    struct ddsi_xpack *xp = ddsi_xpack_new (gv, false);
    for (int i = 0; i < 2; i++)
      write_packed (gv, xp, &wrguid[i], 10 + i);
    ddsi_xpack_send (xp, false);
    ddsi_xpack_free (xp);
    ddsi_thread_state_asleep (thrst);
    dds_sleepfor (DDS_MSECS (100));
    SecurityCoreTests_Type1 sample;
    void *raw = &sample;
    dds_sample_info_t info;
    while (dds_take (rd, &raw, &info, 1, 1) > 0)
      if (info.valid_data && (sample.value == 10 || sample.value == 11))
        received[sample.value - 10] = true;
  }
  CU_ASSERT (received[0]);
  CU_ASSERT (received[1]);

  CU_ASSERT_EQ (dds_delete (dom1), DDS_RETCODE_OK);
  CU_ASSERT_EQ (dds_delete (dom2), DDS_RETCODE_OK);
}
