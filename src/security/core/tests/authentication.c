// Copyright(c) 2006 to 2022 ZettaScale Technology and others
//
// This program and the accompanying materials are made available under the
// terms of the Eclipse Public License v. 2.0 which is available at
// http://www.eclipse.org/legal/epl-2.0, or the Eclipse Distribution License
// v. 1.0 which is available at
// http://www.eclipse.org/org/documents/edl-v10.php.
//
// SPDX-License-Identifier: EPL-2.0 OR BSD-3-Clause

#include <stdlib.h>
#include <stdio.h>
#include <assert.h>
#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#endif

#include "dds/dds.h"
#include "CUnit/Test.h"
#include "CUnit/Theory.h"

#include "dds/version.h"
#include "dds/ddsrt/cdtors.h"
#include "dds/ddsrt/environ.h"
#include "dds/ddsrt/filesystem.h"
#include "dds/ddsrt/heap.h"
#include "dds/ddsrt/io.h"
#include "dds/ddsrt/process.h"
#include "dds/ddsrt/string.h"
#include "dds/ddsi/ddsi_domaingv.h"
#include "dds/ddsi/ddsi_xqos.h"
#include "ddsi__misc.h"

#include "dds/security/dds_security_api.h"

#include "common/config_env.h"
#include "common/authentication_wrapper.h"
#include "common/test_utils.h"
#include "common/security_config_test_utils.h"
#include "common/test_identity.h"
#include "common/cert_utils.h"
#include "SecurityCoreTests.h"

#define ID1 TEST_IDENTITY1_CERTIFICATE
#define ID1K TEST_IDENTITY1_PRIVATE_KEY
#define ID2 TEST_IDENTITY2_CERTIFICATE
#define ID2K TEST_IDENTITY2_PRIVATE_KEY
#define ID3 TEST_IDENTITY3_CERTIFICATE
#define ID3K TEST_IDENTITY3_PRIVATE_KEY
#define CA1 TEST_IDENTITY_CA1_CERTIFICATE
#define CA1K TEST_IDENTITY_CA1_PRIVATE_KEY
#define CA2 TEST_IDENTITY_CA2_CERTIFICATE
#define CA2K TEST_IDENTITY_CA2_PRIVATE_KEY

static const char *config =
    "${CYCLONEDDS_URI}${CYCLONEDDS_URI:+,}"
    "<Domain id=\"any\">"
    "  <Discovery>"
    "    <ExternalDomainId>0</ExternalDomainId>"
    "    <Tag>\\${CYCLONEDDS_PID}</Tag>"
    "  </Discovery>"
    "  <Security>"
    "    <Authentication>"
    "      <Library finalizeFunction=\"finalize_test_authentication_wrapped\" initFunction=\"init_test_authentication_wrapped\" path=\"" WRAPPERLIB_PATH("dds_security_authentication_wrapper") "\"/>"
    "      <IdentityCertificate>data:,${TEST_IDENTITY_CERTIFICATE}</IdentityCertificate>"
    "      <PrivateKey>data:,${TEST_IDENTITY_PRIVATE_KEY}</PrivateKey>"
    "      <IdentityCA>data:,${TEST_IDENTITY_CA_CERTIFICATE}</IdentityCA>"
    "      ${TRUSTED_CA_DIR:+<TrustedCADir>}${TRUSTED_CA_DIR}${TRUSTED_CA_DIR:+</TrustedCADir>}"
    "      ${CRL:+<CRL>}${CRL}${CRL:+</CRL>}"
    "    </Authentication>"
    "    <AccessControl>"
    "      <Library finalizeFunction=\"finalize_access_control\" initFunction=\"init_access_control\"/>"
    "      <Governance><![CDATA[${GOVERNANCE_CONFIG}]]></Governance>"
    "      <PermissionsCA>file:" COMMON_ETC_PATH("default_permissions_ca.pem") "</PermissionsCA>"
    "      <Permissions><![CDATA[${PERMISSIONS_CONFIG}]]></Permissions>"
    "    </AccessControl>"
    "    <Cryptographic>"
    "      <Library finalizeFunction=\"finalize_crypto\" initFunction=\"init_crypto\"/>"
    "    </Cryptographic>"
    "  </Security>"
    "</Domain>";

static const char *config_non_secure =
    "${CYCLONEDDS_URI}${CYCLONEDDS_URI:+,}"
    "<Domain id=\"any\">"
    "  <Discovery>"
    "    <ExternalDomainId>0</ExternalDomainId>"
    "    <Tag>\\${CYCLONEDDS_PID}</Tag>"
    "  </Discovery>"
    "</Domain>";


#define DDS_DOMAINID1 0
#define DDS_DOMAINID2 1

#define DEF_PERM_CONF "file:" COMMON_ETC_PATH("default_permissions.p7s")
#define DEF_GOV_CONF "file:" COMMON_ETC_PATH("default_governance.p7s")

static dds_entity_t g_domain1;
static dds_entity_t g_participant1;
static dds_entity_t g_pub;
static dds_entity_t g_pub_tp;
static dds_entity_t g_wr;

static dds_entity_t g_domain2;
static dds_entity_t g_participant2;
static dds_entity_t g_sub;
static dds_entity_t g_sub_tp;
static dds_entity_t g_rd;

static uint32_t g_topic_nr = 0;

static void init_domain_pp (bool pp_secure, bool exp_pp_fail,
    dds_domainid_t domain_id, const char * id_cert, const char * id_key, const char * id_ca, const char * gov_config, const char * perm_config, const char * trusted_ca_dir, const char * crl,
    const dds_qos_t *participant_qos, dds_entity_t * domain, dds_entity_t * pp)
{
  char *conf;
  if (pp_secure)
  {
    struct kvp config_vars[] =
    {
      { "TEST_IDENTITY_CERTIFICATE", id_cert, 1 },
      { "TEST_IDENTITY_PRIVATE_KEY", id_key, 1 },
      { "TEST_IDENTITY_CA_CERTIFICATE", id_ca, 1 },
      { "TRUSTED_CA_DIR", trusted_ca_dir, 3 },
      { "CRL", crl, 3 },
      { "PERMISSIONS_CONFIG", perm_config, 1 },
      { "GOVERNANCE_CONFIG", gov_config, 1 },
      { NULL, NULL, 0 }
    };
    conf = ddsrt_expand_vars_sh (config, &expand_lookup_vars_env, config_vars);
    CU_ASSERT_EQ_FATAL (expand_lookup_unmatched (config_vars), 0);
  }
  else
  {
    struct kvp config_vars[] = { { NULL, NULL, 0 } };
    conf = ddsrt_expand_vars_sh (config_non_secure, &expand_lookup_vars_env, config_vars);
    CU_ASSERT_EQ_FATAL (expand_lookup_unmatched (config_vars), 0);
  }
  *domain = dds_create_domain (domain_id, conf);
  *pp = dds_create_participant (domain_id, participant_qos, NULL);
  CU_ASSERT_EQ_FATAL (exp_pp_fail, *pp <= 0);
  ddsrt_free (conf);
}

static void authentication_init(
    bool pp1_secure, const char * id1_cert, const char * id1_key, const char * id1_ca, bool exp_pp1_fail, const char * gov_conf1, const char * perm_conf1,
    bool pp2_secure, const char * id2_cert, const char * id2_key, const char * id2_ca, bool exp_pp2_fail, const char * gov_conf2, const char * perm_conf2,
    const char * trusted_ca_dir, const char * crl)
{
  init_domain_pp (pp1_secure, exp_pp1_fail, DDS_DOMAINID1, id1_cert, id1_key, id1_ca, gov_conf1, perm_conf1, trusted_ca_dir, crl, NULL, &g_domain1, &g_participant1);
  init_domain_pp (pp2_secure, exp_pp2_fail, DDS_DOMAINID2, id2_cert, id2_key, id2_ca, gov_conf2, perm_conf2, trusted_ca_dir, crl, NULL, &g_domain2, &g_participant2);
}

static void authentication_fini(bool delete_pp1, bool delete_pp2, void * res[], size_t nres)
{
  if (delete_pp1)
    CU_ASSERT_EQ_FATAL (dds_delete (g_participant1), DDS_RETCODE_OK);
  if (delete_pp2)
    CU_ASSERT_EQ_FATAL (dds_delete (g_participant2), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (dds_delete (g_domain1), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (dds_delete (g_domain2), DDS_RETCODE_OK);
  if (res != NULL)
  {
    for (size_t i = 0; i < nres; i++)
      ddsrt_free (res[i]);
  }
}

#define FM_CA "error: unable to get local issuer certificate"
#define FM_INVK "Failed to finalize digest context"
CU_TheoryDataPoints(ddssec_authentication, id_ca_certs) = {
    CU_DataPoints(const char *,
    /*                         */"valid ID1-ID1",
    /*                          |     */"non-trusted remote CA ID1(CA1)-ID2(CA2)",
    /*                          |      |     */"valid ID1-ID3",
    /*                          |      |      |     */"invalid ca ID1(CA1)-ID1(CA2)",
    /*                          |      |      |      |     */"invalid remote key ID3(K1)"),
    CU_DataPoints(const char *, ID1,   ID2,   ID3,   ID1,   ID3),      /* Identity for domain 2 */
    CU_DataPoints(const char *, ID1K,  ID2K,  ID3K,  ID1K,  ID1K),     /* Private key for domain 2 identity */
    CU_DataPoints(const char *, CA1,   CA2,   CA1,   CA2,   CA1),      /* CA for domain 2 identity */
    CU_DataPoints(bool,         false, false, false, false, false),    /* expect create participant1 fails */
    CU_DataPoints(bool,         false, false, false, true,  false),    /* expect create participant2 fails */
    CU_DataPoints(bool,         false, false, false, true,  false),    /* expect validate local failed for domain 2 */
    CU_DataPoints(const char *, NULL,  NULL,  NULL,  FM_CA, NULL),     /* expected error message for validate local failed */
    CU_DataPoints(bool,         false, true,  false, false, true),     /* expect handshake request failed */
    CU_DataPoints(const char *, NULL,  NULL,  NULL,  NULL,  FM_INVK),  /* expected error message for handshake request failed */
    CU_DataPoints(bool,         false, true,  false, true,  true),     /* expect handshake reply failed */
    CU_DataPoints(const char *, NULL,  FM_CA, NULL,  FM_CA, NULL)      /* expected error message for handshake reply failed */
};
#undef FM_CA
#undef FM_INVK
/* Test the security handshake result in test-cases using identity CA's that match and do not
   match (i.e. a different CA that was not used for creating the identity) the identities used
   in the participants security configuration. */
CU_Theory((const char * test_descr, const char * id2, const char *key2, const char *ca2,
    bool exp_fail_pp1, bool exp_fail_pp2,
    bool exp_fail_local, const char * fail_local_msg,
    bool exp_fail_hs_req, const char * fail_hs_req_msg,
    bool exp_fail_hs_reply, const char * fail_hs_reply_msg),
    ddssec_authentication, id_ca_certs, .timeout=30)
{
  struct Handshake *hs_list;
  int nhs;
  print_test_msg ("running test id_ca_certs: %s\n", test_descr);
  authentication_init (
      true, ID1, ID1K, CA1, exp_fail_pp1, DEF_GOV_CONF, DEF_PERM_CONF,
      true, id2, key2, ca2, exp_fail_pp2, DEF_GOV_CONF, DEF_PERM_CONF,
      NULL, NULL);

  // Domain 1
  validate_handshake (DDS_DOMAINID1, false, NULL, &hs_list, &nhs, DDS_SECS(2));
  for (int n = 0; n < nhs; n++)
    validate_handshake_result (&hs_list[n], exp_fail_hs_req, fail_hs_req_msg, exp_fail_hs_reply, fail_hs_reply_msg);
  handshake_list_fini (hs_list, nhs);

  // Domain 2
  validate_handshake (DDS_DOMAINID2, exp_fail_local, fail_local_msg, &hs_list, &nhs, DDS_SECS(2));
  for (int n = 0; n < nhs; n++)
    validate_handshake_result (&hs_list[n], exp_fail_hs_req, fail_hs_req_msg, exp_fail_hs_reply, fail_hs_reply_msg);
  handshake_list_fini (hs_list, nhs);

  authentication_fini (!exp_fail_pp1, !exp_fail_pp2, NULL, 0);
}

CU_TheoryDataPoints(ddssec_authentication, trusted_ca_dir) = {
    CU_DataPoints(const char *, "",    ".",   "/nonexisting", NULL),
    CU_DataPoints(bool,         false, false, true,           false)
};
/* Test correct and incorrect values for the trusted CA directory in the
   authentication plugin configuration */
CU_Theory((const char * ca_dir, bool exp_fail), ddssec_authentication, trusted_ca_dir)
{
  print_test_msg ("Testing custom CA dir: %s\n", ca_dir);
  authentication_init (
      true, ID1, ID1K, CA1, exp_fail, DEF_GOV_CONF, DEF_PERM_CONF,
      true, ID1, ID1K, CA1, exp_fail, DEF_GOV_CONF, DEF_PERM_CONF,
      ca_dir, NULL);
  if (!exp_fail)
  {
    validate_handshake_nofail (DDS_DOMAINID1, DDS_SECS (2));
    validate_handshake_nofail (DDS_DOMAINID2, DDS_SECS (2));
  }
  authentication_fini (!exp_fail, !exp_fail, NULL, 0);
}

#define S(n) (n)
#define M(n) (S(n)*60)
#define H(n) (M(n)*60)
#define D(n) (H(n)*24)
CU_TheoryDataPoints(ddssec_authentication, expired_cert) = {
    CU_DataPoints(const char *,
    /*                      */"all valid 1d",
    /*                       |     */"ca expired",
    /*                       |      |     */"id1 expired",
    /*                       |      |      |     */"id2 expired",
    /*                       |      |      |      |     */"ca and id1 1min valid",
    /*                       |      |      |      |      |     */"id1 and id2 1s valid, delay 2100ms",
    /*                       |      |      |      |      |      |     */"id1 valid after 1s, delay 1100ms",
    /*                       |      |      |      |      |      |      |     */"id1 expires during session",
    /*                       |      |      |      |      |      |      |      |      */"ca expires during session"),
    CU_DataPoints(int32_t,   0,     -M(1), 0,     0,     0,     0,     0,     0,      0     ),  /* CA1 not before */
    CU_DataPoints(int32_t,   D(1),  -S(1), D(1),  D(1),  M(1),  D(1),  D(1),  D(1),   S(4)  ),  /* CA1 not after (offset from local time) */
    CU_DataPoints(int32_t,   0,     0,     -D(1), 0,     0,     0,     S(1),  0,      0     ),  /* ID1 not before (offset from local time) */
    CU_DataPoints(int32_t,   D(1),  D(1),  -S(1), D(1),  M(1),  S(1),  D(1),  S(4),   D(1)  ),  /* ID1 not after (offset from local time) */
    CU_DataPoints(bool,      false, true,  true,  false, false, true,  false, false,  false ),  /* expect validate local ID1 fail */
    CU_DataPoints(int32_t,   0,     0,     0,     -D(1), 0,     0,     0,     0,      0     ),  /* ID2 not before (offset from local time) */
    CU_DataPoints(int32_t,   D(1),  D(1),  D(1),  -S(1), D(1),  S(1),  D(1),  D(1),   D(1)  ),  /* ID2 not after (offset from local time) */
    CU_DataPoints(bool,      false, true,  false, true,  false, true,  false, false,  false ),  /* expect validate local ID2 fail */
    CU_DataPoints(uint32_t,  0,     0,     0,     0,     0,     2100,  1100,  0,      0     ),  /* delay (ms) after generating certificate */
    CU_DataPoints(uint32_t,  1,     0,     0,     0,     1,     0,     1,     10000,  10000 ),  /* write/read data during x ms */
    CU_DataPoints(bool,      false, false, false, false, false, false, false, true,   true  ),  /* expect read data failure */
};
/* Test the security handshake result and check communication for scenarios using
   valid identities, identities that are expired and identities that are not yet valid.
   A test case using an identity that expires during the test is also included. */
CU_Theory(
  (const char * test_descr, int32_t ca_not_before, int32_t ca_not_after,
    int32_t id1_not_before, int32_t id1_not_after, bool id1_local_fail,
    int32_t id2_not_before, int32_t id2_not_after, bool id2_local_fail,
    uint32_t delay, uint32_t write_read_dur, bool exp_read_fail),
  ddssec_authentication, expired_cert, .timeout=30)
{
  print_test_msg ("running test expired_cert: %s\n", test_descr);

  char topic_name[100];
  create_topic_name("ddssec_authentication_", g_topic_nr++, topic_name, sizeof (topic_name));

  print_test_msg ("generate ids (id1: %d-%d, id2: %d-%d):\n", id1_not_before, id1_not_after, id2_not_before, id2_not_after);
  char *ca, *id1, *id2, *id1_subj, *id2_subj;
  ca = generate_ca ("ca1", CA1K, ca_not_before, ca_not_after);
  id1 = generate_identity (ca, CA1K, "id1", ID1K, id1_not_before, id1_not_after, &id1_subj);
  id2 = generate_identity (ca, CA1K, "id2", ID1K, id2_not_before, id2_not_after, &id2_subj);
  dds_sleepfor (DDS_MSECS (delay));

  char * grants[] = {
    get_permissions_default_grant ("id1", id1_subj, topic_name),
    get_permissions_default_grant ("id2", id2_subj, topic_name) };
  char * perm_config = get_permissions_config (grants, 2, true);
  authentication_init (
    true, id1, ID1K, ca, id1_local_fail, DEF_GOV_CONF, perm_config,
    true, id2, ID1K, ca, id2_local_fail, DEF_GOV_CONF, perm_config,
    NULL, NULL);
  validate_handshake (DDS_DOMAINID1, id1_local_fail, NULL, NULL, NULL, DDS_SECS(2));
  validate_handshake (DDS_DOMAINID2, id2_local_fail, NULL, NULL, NULL, DDS_SECS(2));
  if (write_read_dur > 0)
  {
    rd_wr_init (g_participant1, &g_pub, &g_pub_tp, &g_wr, g_participant2, &g_sub, &g_sub_tp, &g_rd, topic_name);
    sync_writer_to_readers(g_participant1, g_wr, 1, dds_time() + DDS_SECS(2));
    write_read_for (g_wr, g_participant2, g_rd, DDS_MSECS (write_read_dur), false, exp_read_fail);
  }
  authentication_fini (!id1_local_fail, !id2_local_fail, (void * []){ grants[0], grants[1], perm_config, ca, id1_subj, id2_subj, id1, id2 }, 8);
}
#undef D
#undef H
#undef M

/* Creates a directory with a file for each of the certificates, such that the trusted CA list
   has them in the given order. That list is in the order in which the file system returns the
   files, so create the files first and then write the certificates in that order. */
static char *create_trusted_ca_dir (const char *name, const char *certs[], size_t ncerts)
{
  char *dir;
  ddsrt_asprintf (&dir, "ddssec_authentication_%s_%"PRIdPID, name, ddsrt_getpid ());
#ifdef _WIN32
  CU_ASSERT_EQ_FATAL (_mkdir (dir), 0);
#else
  CU_ASSERT_EQ_FATAL (mkdir (dir, 0700), 0);
#endif
  for (size_t i = 0; i < ncerts; i++)
  {
    char *path;
    ddsrt_asprintf (&path, "%s/%c.pem", dir, (char) ('a' + i));
    FILE *fp = fopen (path, "w");
    CU_ASSERT_FATAL (fp != NULL);
    fclose (fp);
    ddsrt_free (path);
  }

  ddsrt_dir_handle_t d;
  struct ddsrt_dirent entry;
  size_t n = 0;
  CU_ASSERT_EQ_FATAL (ddsrt_opendir (dir, &d), DDS_RETCODE_OK);
  while (ddsrt_readdir (d, &entry) == DDS_RETCODE_OK)
  {
    if (strcmp (entry.d_name, ".") == 0 || strcmp (entry.d_name, "..") == 0)
      continue;
    CU_ASSERT_FATAL (n < ncerts);
    char *path;
    ddsrt_asprintf (&path, "%s/%s", dir, entry.d_name);
    FILE *fp = fopen (path, "w");
    CU_ASSERT_FATAL (fp != NULL);
    CU_ASSERT_EQ_FATAL (fputs (certs[n++], fp) >= 0, true);
    fclose (fp);
    ddsrt_free (path);
  }
  ddsrt_closedir (d);
  CU_ASSERT_EQ_FATAL (n, ncerts);
  return dir;
}

static void remove_trusted_ca_dir (char *dir, size_t ncerts)
{
  for (size_t i = 0; i < ncerts; i++)
  {
    char *path;
    ddsrt_asprintf (&path, "%s/%c.pem", dir, (char) ('a' + i));
    (void) remove (path);
    ddsrt_free (path);
  }
#ifdef _WIN32
  (void) _rmdir (dir);
#else
  (void) rmdir (dir);
#endif
  ddsrt_free (dir);
}

/* A remote identity can't remain valid beyond the end of the validity period of the
   trusted CA that it was verified with. Domain 1 trusts CA A and CA B, and the identity
   of domain 2 is signed by B, which expires long before that identity and before A. This
   must not depend on the position of B in the list of trusted CAs. Domain 2 uses a renewed certificate of B (with the same name and key) as
   its identity CA, so that only domain 1 revokes an identity when B expires. */
CU_TheoryDataPoints(ddssec_authentication, trusted_ca_expiry) = {
    CU_DataPoints(bool, false, true), /* signing CA is the first in the list */
};
CU_Theory((bool signing_ca_first), ddssec_authentication, trusted_ca_expiry, .timeout = 60)
{
  print_test_msg ("running test trusted_ca_expiry: signing CA %s\n", signing_ca_first ? "first" : "second");

  char topic_name[100];
  create_topic_name ("ddssec_authentication_", g_topic_nr++, topic_name, sizeof (topic_name));

  char *ca_a = generate_ca ("ca_a", CA1K, 0, 86400);
  char *ca_b = generate_ca ("ca_b", CA2K, 0, 4);
  char *ca_b_renewed = generate_ca ("ca_b", CA2K, 0, 86400);
  char *id1_subj, *id2_subj;
  char *id1 = generate_identity (ca_a, CA1K, "id1", ID1K, 0, 86400, &id1_subj);
  char *id2 = generate_identity (ca_b, CA2K, "id2", ID1K, 0, 86400, &id2_subj);
  char *dir1 = create_trusted_ca_dir ("ca_dir1", (const char *[]) { signing_ca_first ? ca_b : ca_a, signing_ca_first ? ca_a : ca_b }, 2);
  char *dir2 = create_trusted_ca_dir ("ca_dir2", (const char *[]) { ca_a, ca_b_renewed }, 2);

  char *grants[] = {
    get_permissions_default_grant ("id1", id1_subj, topic_name),
    get_permissions_default_grant ("id2", id2_subj, topic_name) };
  char *perm_config = get_permissions_config (grants, 2, true);
  init_domain_pp (true, false, DDS_DOMAINID1, id1, ID1K, ca_a, DEF_GOV_CONF, perm_config, dir1, NULL, NULL, &g_domain1, &g_participant1);
  init_domain_pp (true, false, DDS_DOMAINID2, id2, ID1K, ca_b_renewed, DEF_GOV_CONF, perm_config, dir2, NULL, NULL, &g_domain2, &g_participant2);

  struct message *msg;
  const ddsrt_mtime_t tend = ddsrt_mtime_add_duration (ddsrt_time_monotonic (), DDS_SECS (2));
  CU_ASSERT_EQ_FATAL (test_authentication_plugin_take_msg (DDS_DOMAINID1, MESSAGE_KIND_VALIDATE_REMOTE_IDENTITY, 0, 0, 0, tend, &msg), TAKE_MESSAGE_OK);
  const DDS_Security_IdentityHandle remote_identity = msg->ridHandle;
  test_authentication_plugin_release_msg (msg);
  validate_handshake_nofail (DDS_DOMAINID1, DDS_SECS (2));

  // Domain 1 revokes the identity of domain 2 when B expires, after about 4s
  const ddsrt_mtime_t trevoke = ddsrt_mtime_add_duration (ddsrt_time_monotonic (), DDS_SECS (10));
  CU_ASSERT_EQ_FATAL (test_authentication_plugin_take_msg (DDS_DOMAINID1, MESSAGE_KIND_REVOKE_IDENTITY, 0, 0, 0, trevoke, &msg), TAKE_MESSAGE_OK);
  CU_ASSERT_EQ (msg->ridHandle, remote_identity);
  test_authentication_plugin_release_msg (msg);

  authentication_fini (true, true, (void * []) { grants[0], grants[1], perm_config, ca_a, ca_b, ca_b_renewed, id1_subj, id2_subj, id1, id2 }, 10);
  remove_trusted_ca_dir (dir1, 2);
  remove_trusted_ca_dir (dir2, 2);
}

/* Test communication for a non-secure participant with a secure participant that
   allows unauthenticated nodes in its governance configuration. Samples for a secured
   topic should not be received by a reader in the non-secure participant; samples for
   a non-secure topic should. */
CU_Test(ddssec_authentication, unauthenticated_pp)
{
  char topic_name_secure[100];
  char topic_name_plain[100];
  create_topic_name ("ddssec_authentication_secure_", g_topic_nr++, topic_name_secure, sizeof (topic_name_secure));
  create_topic_name ("ddssec_authentication_plain_", g_topic_nr++, topic_name_plain, sizeof (topic_name_plain));

  /* create ca and id1 cert that will not expire during this test */
  char *ca, *id1, *id1_subj;
  ca = generate_ca ("ca1", TEST_IDENTITY_CA1_PRIVATE_KEY, 0, 3600);
  id1 = generate_identity (ca, TEST_IDENTITY_CA1_PRIVATE_KEY, "id1", TEST_IDENTITY1_PRIVATE_KEY, 0, 3600, &id1_subj);

  char * grants[] = { get_permissions_default_grant ("id1", id1_subj, topic_name_secure) };
  char * perm_config = get_permissions_config (grants, 1, true);

  char * topic_rule_sec = get_governance_topic_rule (topic_name_secure, true, true, true, true, PK_E, BPK_N);
  char * topic_rule_plain = get_governance_topic_rule (topic_name_plain, false, false, false, false, PK_N, BPK_N);
  char * gov_topic_rules;
  ddsrt_asprintf(&gov_topic_rules, "%s%s", topic_rule_sec, topic_rule_plain);
  char * gov_config = get_governance_config (true, true, PK_N, PK_N, PK_N, gov_topic_rules, true);

  authentication_init (
    true, id1, TEST_IDENTITY1_PRIVATE_KEY, ca, false, gov_config, perm_config,
    false, NULL, NULL, NULL, false, NULL, NULL,
    NULL, NULL);

  print_test_msg ("writing sample for plain topic\n");
  dds_entity_t pub, sub, pub_tp, sub_tp, wr, rd;
  print_test_msg (".. init\n");
  rd_wr_init (g_participant1, &pub, &pub_tp, &wr, g_participant2, &sub, &sub_tp, &rd, topic_name_plain);
  print_test_msg (".. sync\n");
  sync_writer_to_readers(g_participant1, wr, 1, dds_time() + DDS_SECS(5));
  print_test_msg (".. write/read\n");
  write_read_for (wr, g_participant2, rd, DDS_MSECS (10), false, false);

  print_test_msg ("writing sample for secured topic\n");
  dds_entity_t spub, ssub, spub_tp, ssub_tp, swr, srd;
  print_test_msg (".. init\n");
  rd_wr_init (g_participant1, &spub, &spub_tp, &swr, g_participant2, &ssub, &ssub_tp, &srd, topic_name_secure);
  print_test_msg (".. sync\n");
  sync_writer_to_readers(g_participant1, swr, 0, dds_time() + DDS_SECS(2));
  print_test_msg (".. write/read\n");
  write_read_for (swr, g_participant2, srd, DDS_MSECS (10), false, true);

  print_test_msg ("authentication_fini\n");
  authentication_fini (true, true, (void * []) { gov_config, gov_topic_rules, topic_rule_sec, topic_rule_plain, grants[0], perm_config, ca, id1_subj, id1 }, 9);
  print_test_msg ("done\n");
}

CU_TheoryDataPoints(ddssec_authentication, unauthenticated_access_control) = {
  CU_DataPoints(bool, false, false, true, true),
  CU_DataPoints(bool, false, true, false, true)
};

/* Access control alone must exclude unauthenticated peers when either local
   access flag is set, including the flag for the opposite endpoint direction. */
CU_Theory((bool read_ac, bool write_ac), ddssec_authentication, unauthenticated_access_control, .timeout=30)
{
  char *ca = generate_ca ("ca1", TEST_IDENTITY_CA1_PRIVATE_KEY, 0, 3600);
  char *subject;
  char *identity = generate_identity (ca, TEST_IDENTITY_CA1_PRIVATE_KEY, "id1", TEST_IDENTITY1_PRIVATE_KEY, 0, 3600, &subject);
  char *grant = get_permissions_default_grant ("id1", subject, "*");
  char *permissions = get_permissions_config (&grant, 1, true);
  char *control_rule = get_governance_topic_rule ("ddssec_authentication_unauth_control_*", false, false, false, false, PK_N, BPK_N);
  char *topic_rule = get_governance_topic_rule ("*", false, false, read_ac, write_ac, PK_N, BPK_N);
  char *topic_rules;
  ddsrt_asprintf (&topic_rules, "%s%s", control_rule, topic_rule);
  char *governance = get_governance_config (true, true, PK_N, PK_N, PK_N, topic_rules, true);
  authentication_init (
    true, identity, TEST_IDENTITY1_PRIVATE_KEY, ca, false, governance, permissions,
    false, NULL, NULL, NULL, false, NULL, NULL, NULL, NULL);

  /* Establish discovery and communication in both directions before negative
     checks, so broken discovery cannot masquerade as access-control denial. */
  for (unsigned direction = 0; direction < 2; direction++)
  {
    char topic_name[100];
    create_topic_name ("ddssec_authentication_unauth_control_", g_topic_nr++, topic_name, sizeof (topic_name));
    const dds_entity_t writer_pp = direction == 0 ? g_participant1 : g_participant2;
    const dds_entity_t reader_pp = direction == 0 ? g_participant2 : g_participant1;
    dds_entity_t pub, sub, pub_tp, sub_tp, wr, rd;
    rd_wr_init (writer_pp, &pub, &pub_tp, &wr, reader_pp, &sub, &sub_tp, &rd, topic_name);
    sync_writer_to_readers (writer_pp, wr, 1, dds_time () + DDS_SECS (2));
    sync_reader_to_writers (reader_pp, rd, 1, dds_time () + DDS_SECS (2));
    write_read_for (wr, reader_pp, rd, DDS_MSECS (10), false, false);
  }

  for (unsigned direction = 0; direction < 2; direction++)
  {
    char topic_name[100];
    create_topic_name ("ddssec_authentication_unauth_ac_", g_topic_nr++, topic_name, sizeof (topic_name));
    const dds_entity_t writer_pp = direction == 0 ? g_participant1 : g_participant2;
    const dds_entity_t reader_pp = direction == 0 ? g_participant2 : g_participant1;
    const bool denied = read_ac || write_ac;
    dds_entity_t pub, sub, pub_tp, sub_tp, wr, rd;
    rd_wr_init (writer_pp, &pub, &pub_tp, &wr, reader_pp, &sub, &sub_tp, &rd, topic_name);
    if (direction == 0)
      sync_writer_to_readers (writer_pp, wr, denied ? 0 : 1, dds_time () + DDS_SECS (2));
    else
      sync_reader_to_writers (reader_pp, rd, denied ? 0 : 1, dds_time () + DDS_SECS (2));
    write_read_for (wr, reader_pp, rd, DDS_MSECS (10), false, denied);
  }

  authentication_fini (true, true, (void *[]) {
    ca, subject, identity, grant, permissions, control_rule, topic_rule, topic_rules, governance
  }, 9);
}

static void wait_discovered_endpoint (dds_entity_t participant, dds_entity_t endpoint, bool writer)
{
  dds_guid_t guid;
  CU_ASSERT_EQ_FATAL (dds_get_guid (endpoint, &guid), DDS_RETCODE_OK);
  dds_entity_t rd = dds_create_reader (participant,
    writer ? DDS_BUILTIN_TOPIC_DCPSPUBLICATION : DDS_BUILTIN_TOPIC_DCPSSUBSCRIPTION, NULL, NULL);
  CU_ASSERT_GT_FATAL (rd, 0);
  dds_entity_t condition = dds_create_readcondition (rd, DDS_ANY_STATE);
  CU_ASSERT_GT_FATAL (condition, 0);
  dds_entity_t ws = dds_create_waitset (participant);
  CU_ASSERT_GT_FATAL (ws, 0);
  CU_ASSERT_EQ_FATAL (dds_waitset_attach (ws, condition, condition), DDS_RETCODE_OK);
  const dds_time_t deadline = dds_time () + DDS_SECS (5);
  bool found = false;
  while (!found)
  {
    void *samples[16] = { NULL };
    dds_sample_info_t info[16];
    dds_return_t n = dds_take (rd, samples, info, 16, 16);
    CU_ASSERT_GEQ_FATAL (n, 0);
    for (dds_return_t i = 0; i < n; i++)
    {
      const dds_builtintopic_endpoint_t *data = samples[i];
      if (info[i].valid_data && memcmp (&data->key, &guid, sizeof (guid)) == 0)
        found = true;
    }
    if (n > 0)
      CU_ASSERT_EQ_FATAL (dds_return_loan (rd, samples, n), DDS_RETCODE_OK);
    if (!found)
      CU_ASSERT_GT_FATAL (dds_waitset_wait_until (ws, NULL, 0, deadline), 0);
  }
  CU_ASSERT_EQ_FATAL (dds_delete (ws), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (dds_delete (rd), DDS_RETCODE_OK);
}

static void check_unauthenticated_endpoints (
  dds_entity_t local_pp, dds_entity_t local_wr, dds_entity_t local_rd,
  dds_entity_t remote_pp, dds_entity_t remote_wr, dds_entity_t remote_rd)
{
  sync_writer_to_readers (local_pp, local_wr, 0, dds_time () + DDS_SECS (1));
  sync_reader_to_writers (local_pp, local_rd, 0, dds_time () + DDS_SECS (1));
  write_read_for (local_wr, remote_pp, remote_rd, DDS_MSECS (10), false, true);
  write_read_for (remote_wr, local_pp, local_rd, DDS_MSECS (10), false, true);
}

CU_TheoryDataPoints(ddssec_authentication, endpoint_authentication) = {
  CU_DataPoints(bool, false, true, true),  /* fail authentication */
  CU_DataPoints(bool, false, false, true)  /* allow unauthenticated fallback */
};

/* Endpoint ACL and all cryptographic protection are disabled. Authentication
   must independently gate each local/remote participant pair, even after the
   same remote participant has authenticated with another local participant. */
CU_Theory((bool fail, bool allow_unauthenticated), ddssec_authentication, endpoint_authentication, .timeout=60)
{
  char *ca = generate_ca ("ca1", TEST_IDENTITY_CA1_PRIVATE_KEY, 0, 3600);
  char *subjects[2];
  char *identities[] = {
    generate_identity (ca, TEST_IDENTITY_CA1_PRIVATE_KEY, "id1", TEST_IDENTITY1_PRIVATE_KEY, 0, 3600, &subjects[0]),
    generate_identity (ca, TEST_IDENTITY_CA1_PRIVATE_KEY, "id2", TEST_IDENTITY1_PRIVATE_KEY, 0, 3600, &subjects[1])
  };
  char *grants[] = {
    get_permissions_default_grant ("local", subjects[0], "*"),
    get_permissions_default_grant ("remote", subjects[1], "*")
  };
  char *permissions = get_permissions_config (grants, 2, true);
  char *topic_rule = get_governance_topic_rule ("*", false, false, false, false, PK_N, BPK_N);
  char *governance = get_governance_config (allow_unauthenticated, true, PK_N, PK_N, PK_N, topic_rule, true);
  dds_qos_t *controlled_qos = dds_create_qos ();
  /* An explicit Property QoS replaces the complete configured policy. */
  dds_qset_prop (controlled_qos, DDS_SEC_PROP_AUTH_LIBRARY_PATH, WRAPPERLIB_PATH("dds_security_authentication_wrapper"));
  dds_qset_prop (controlled_qos, DDS_SEC_PROP_AUTH_LIBRARY_INIT, "init_test_authentication_wrapped");
  dds_qset_prop (controlled_qos, DDS_SEC_PROP_AUTH_LIBRARY_FINALIZE, "finalize_test_authentication_wrapped");
  dds_qset_prop (controlled_qos, DDS_SEC_PROP_ACCESS_LIBRARY_PATH, "dds_security_ac");
  dds_qset_prop (controlled_qos, DDS_SEC_PROP_ACCESS_LIBRARY_INIT, "init_access_control");
  dds_qset_prop (controlled_qos, DDS_SEC_PROP_ACCESS_LIBRARY_FINALIZE, "finalize_access_control");
  dds_qset_prop (controlled_qos, DDS_SEC_PROP_CRYPTO_LIBRARY_PATH, "dds_security_crypto");
  dds_qset_prop (controlled_qos, DDS_SEC_PROP_CRYPTO_LIBRARY_INIT, "init_crypto");
  dds_qset_prop (controlled_qos, DDS_SEC_PROP_CRYPTO_LIBRARY_FINALIZE, "finalize_crypto");
  dds_qset_prop (controlled_qos, DDS_SEC_PROP_ACCESS_PERMISSIONS_CA, "file:" COMMON_ETC_PATH("default_permissions_ca.pem"));
  dds_qset_prop (controlled_qos, DDS_SEC_PROP_ACCESS_PERMISSIONS, permissions);
  dds_qset_prop (controlled_qos, DDS_SEC_PROP_ACCESS_GOVERNANCE, governance);
  const char *identity_properties[] = { DDS_SEC_PROP_AUTH_IDENTITY_CERT, DDS_SEC_PROP_AUTH_PRIV_KEY, DDS_SEC_PROP_AUTH_IDENTITY_CA };
  const char *identity_values[] = { identities[0], TEST_IDENTITY1_PRIVATE_KEY, ca };
  for (size_t i = 0; i < sizeof (identity_properties) / sizeof (identity_properties[0]); i++)
  {
    char *value;
    ddsrt_asprintf (&value, "data:,%s", identity_values[i]);
    dds_qset_prop (controlled_qos, identity_properties[i], value);
    ddsrt_free (value);
  }
  dds_qset_prop (controlled_qos, TEST_AUTH_HANDSHAKE_CONTROL_PROPERTY, allow_unauthenticated ? "failed" : "pending");

  /* Install the override during local identity validation, before discovery
     can start a handshake. The unrestricted local is created first. */
  init_domain_pp (true, false, DDS_DOMAINID1, identities[0], TEST_IDENTITY1_PRIVATE_KEY, ca,
    governance, permissions, NULL, NULL, allow_unauthenticated ? controlled_qos : NULL, &g_domain1, &g_participant1);
  dds_entity_t controlled_pp = allow_unauthenticated ? g_participant1 :
    dds_create_participant (DDS_DOMAINID1, controlled_qos, NULL);
  CU_ASSERT_GT_FATAL (controlled_pp, 0);
  struct dds_security_authentication_impl *local_auth = get_authentication_context (controlled_pp);
  char *remote_identity;
  ddsrt_asprintf (&remote_identity, "data:,%s", identities[1]);
  dds_qset_prop (controlled_qos, DDS_SEC_PROP_AUTH_IDENTITY_CERT, remote_identity);
  ddsrt_free (remote_identity);
  init_domain_pp (true, false, DDS_DOMAINID2, identities[1], TEST_IDENTITY1_PRIVATE_KEY, ca,
    governance, permissions, NULL, NULL, allow_unauthenticated ? controlled_qos : NULL, &g_domain2, &g_participant2);
  dds_delete_qos (controlled_qos);

  char outgoing[100], incoming[100];
  create_topic_name ("ddssec_authentication_outgoing_", g_topic_nr++, outgoing, sizeof (outgoing));
  create_topic_name ("ddssec_authentication_incoming_", g_topic_nr++, incoming, sizeof (incoming));
  dds_entity_t pub, sub, pub_tp, sub_tp, local_wr, local_rd, remote_wr, remote_rd;
  const dds_entity_t initial_pp = allow_unauthenticated ? controlled_pp : g_participant1;
  rd_wr_init (initial_pp, &pub, &pub_tp, &local_wr, g_participant2, &sub, &sub_tp, &remote_rd, outgoing);
  rd_wr_init (g_participant2, &pub, &pub_tp, &remote_wr, initial_pp, &sub, &sub_tp, &local_rd, incoming);

  CU_ASSERT_FATAL (test_authentication_wait_handshake_override (local_auth,
    ddsrt_mtime_add_duration (ddsrt_time_monotonic (), DDS_SECS (5))));
  wait_discovered_endpoint (controlled_pp, remote_wr, true);
  wait_discovered_endpoint (controlled_pp, remote_rd, false);

  if (!allow_unauthenticated)
  {
    const dds_entity_t admitted_wr = local_wr, admitted_rd = local_rd;
    sync_writer_to_readers (g_participant1, admitted_wr, 1, dds_time () + DDS_SECS (5));
    sync_reader_to_writers (g_participant1, admitted_rd, 1, dds_time () + DDS_SECS (5));
    write_read_for (admitted_wr, g_participant2, remote_rd, DDS_MSECS (10), false, false);
    write_read_for (remote_wr, g_participant1, admitted_rd, DDS_MSECS (10), false, false);

    /* Create the controlled endpoints only after the remote participant has
       authenticated with the first local participant. This forces matching
       against the same remote proxies while this local pair is still pending. */
    dds_qos_t *qos = get_default_test_qos ();
    pub_tp = dds_create_topic (controlled_pp, &SecurityCoreTests_Type1_desc, outgoing, NULL, NULL);
    sub_tp = dds_create_topic (controlled_pp, &SecurityCoreTests_Type1_desc, incoming, NULL, NULL);
    CU_ASSERT_GT_FATAL (pub_tp, 0);
    CU_ASSERT_GT_FATAL (sub_tp, 0);
    local_wr = dds_create_writer (controlled_pp, pub_tp, qos, NULL);
    local_rd = dds_create_reader (controlled_pp, sub_tp, qos, NULL);
    CU_ASSERT_GT_FATAL (local_wr, 0);
    CU_ASSERT_GT_FATAL (local_rd, 0);
    dds_delete_qos (qos);
    CU_ASSERT_EQ_FATAL (dds_set_status_mask (local_wr, DDS_PUBLICATION_MATCHED_STATUS), DDS_RETCODE_OK);
    CU_ASSERT_EQ_FATAL (dds_set_status_mask (local_rd, DDS_SUBSCRIPTION_MATCHED_STATUS), DDS_RETCODE_OK);

    check_unauthenticated_endpoints (controlled_pp, local_wr, local_rd, g_participant2, remote_wr, remote_rd);
    test_authentication_set_handshake_result (local_auth, fail ? DDS_SECURITY_VALIDATION_FAILED : DDS_SECURITY_VALIDATION_OK);
    if (fail)
    {
      CU_ASSERT_FATAL (test_authentication_wait_handshake_override (local_auth,
        ddsrt_mtime_add_duration (ddsrt_time_monotonic (), DDS_SECS (5))));
      check_unauthenticated_endpoints (controlled_pp, local_wr, local_rd, g_participant2, remote_wr, remote_rd);
      /* Rejecting this pair must not disrupt the already admitted pair. */
      write_read_for (admitted_wr, g_participant2, remote_rd, DDS_MSECS (10), false, false);
      /* Earlier negative checks also publish to the admitted reader. */
      SecurityCoreTests_Type1 old_sample;
      void *samples[] = { &old_sample };
      dds_sample_info_t info;
      dds_return_t n;
      while ((n = dds_take (admitted_rd, samples, &info, 1, 1)) > 0)
        ;
      CU_ASSERT_EQ_FATAL (n, 0);
      write_read_for (remote_wr, g_participant1, admitted_rd, DDS_MSECS (10), false, false);
    }
  }
  else
  {
    struct dds_security_authentication_impl *remote_auth = get_authentication_context (g_participant2);
    CU_ASSERT_FATAL (test_authentication_wait_handshake_override (remote_auth,
      ddsrt_mtime_add_duration (ddsrt_time_monotonic (), DDS_SECS (5))));
  }

  if (!fail || allow_unauthenticated)
  {
    CU_ASSERT_EQ_FATAL (dds_set_status_mask (local_rd, DDS_SUBSCRIPTION_MATCHED_STATUS), DDS_RETCODE_OK);
    sync_writer_to_readers (controlled_pp, local_wr, 1, dds_time () + DDS_SECS (5));
    sync_reader_to_writers (controlled_pp, local_rd, 1, dds_time () + DDS_SECS (5));
    write_read_for (local_wr, g_participant2, remote_rd, DDS_MSECS (10), false, false);
    write_read_for (remote_wr, controlled_pp, local_rd, DDS_MSECS (10), false, false);
  }

  authentication_fini (true, true, (void *[]) {
    ca, subjects[0], subjects[1], identities[0], identities[1], grants[0], grants[1], permissions, topic_rule, governance
  }, 10);
}

CU_TheoryDataPoints(ddssec_authentication, crl) = {
    CU_DataPoints(const char *, "",    "/nonexisting", TEST_CRL, NULL),
    CU_DataPoints(bool,         false, true,           true,     false),
};
/* Test correct and incorrect values for the trusted CA directory in the
   authentication plugin configuration */
CU_Theory((const char * crl, bool exp_fail), ddssec_authentication, crl)
{
  print_test_msg ("Testing CRL: %s\n", crl);
  // The subject name of the revoked identity differs from that of the identity in the
  // default permissions document (it has no emailAddress), so it needs its own grant
  char *grant = get_permissions_default_grant ("revoked",
      "CN=Alice Example,O=Example Organization,OU=Organizational Unit Name,L=Locality Name,ST=OV,C=NL", "*");
  char *perm_config = get_permissions_config (&grant, 1, true);
  authentication_init (
      true, TEST_REVOKED_IDENTITY_CERTIFICATE, TEST_REVOKED_IDENTITY_PRIVATE_KEY, CA1, exp_fail, DEF_GOV_CONF, perm_config,
      true, TEST_REVOKED_IDENTITY_CERTIFICATE, TEST_REVOKED_IDENTITY_PRIVATE_KEY, CA1, exp_fail, DEF_GOV_CONF, perm_config,
      NULL, crl);
  if (!exp_fail)
  {
    validate_handshake_nofail (DDS_DOMAINID1, DDS_SECS (2));
    validate_handshake_nofail (DDS_DOMAINID2, DDS_SECS (2));
  }
  authentication_fini (!exp_fail, !exp_fail, (void *[]) { grant, perm_config }, 2);
}
