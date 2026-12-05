// Copyright(c) 2026 ZettaScale Technology and others
//
// This program and the accompanying materials are made available under the
// terms of the Eclipse Public License v. 2.0 which is available at
// http://www.eclipse.org/legal/epl-2.0, or the Eclipse Distribution License
// v. 1.0 which is available at
// http://www.eclipse.org/org/documents/edl-v10.php.
//
// SPDX-License-Identifier: EPL-2.0 OR BSD-3-Clause

/* Regression test for the segfault when an unsecured participant is deleted
   while a secure participant is still alive in the same domain.

   ddsi_omg_security_get_secure_context() returns the domain-level security
   context, so it becomes non-NULL for every participant in the domain as soon
   as one participant has loaded the security plugins -- including participants
   created without any "dds.sec." QoS properties.  Those never ran through
   ddsi_omg_security_register_participant(), so their pp->sec_attr stays NULL.
   ddsi_omg_security_deregister_participant() used to dereference pp->sec_attr
   unconditionally, which crashed the garbage collection thread.

   The domain configuration below deliberately carries no <Security> section:
   security is configured per participant through the QoS properties, which is
   what makes it possible to mix a secured and an unsecured participant in one
   domain. */

#include <stdlib.h>
#include <string.h>

#include "dds/dds.h"
#include "CUnit/Test.h"

#include "dds/ddsrt/heap.h"
#include "dds/ddsrt/string.h"
#include "dds/ddsrt/environ.h"
#include "dds/ddsrt/sync.h"
#include "dds/ddsi/ddsi_domaingv.h"
#include "dds/ddsi/ddsi_participant.h"
#include "dds/ddsi/ddsi_entity_index.h"
#include "dds/ddsi/ddsi_thread.h"
#include "ddsi__security_omg.h"
#include "dds__entity.h"

#include "SecurityCoreTests.h"

#include "common/config_env.h"
#include "common/test_identity.h"
#include "common/test_utils.h"

#define DDS_DOMAINID 0

/* No <Security> section: the domain itself is not security-configured, so a
   participant created with a NULL QoS stays unsecured. */
static const char *config =
    "${CYCLONEDDS_URI}${CYCLONEDDS_URI:+,}"
    "<Domain id=\"any\">"
    "  <Discovery>"
    "    <ExternalDomainId>0</ExternalDomainId>"
    "    <Tag>\\${CYCLONEDDS_PID}</Tag>"
    "  </Discovery>"
    "</Domain>";

static dds_entity_t g_domain;

/* QoS that turns a participant into a secured one. */
static dds_qos_t *secure_pp_qos (void)
{
  dds_qos_t *qos = dds_create_qos ();
  CU_ASSERT_NEQ_FATAL (qos, NULL);
  dds_qset_prop (qos, "dds.sec.auth.library.path", "dds_security_auth");
  dds_qset_prop (qos, "dds.sec.auth.library.init", "init_authentication");
  dds_qset_prop (qos, "dds.sec.auth.library.finalize", "finalize_authentication");
  dds_qset_prop (qos, "dds.sec.auth.identity_ca", "data:," TEST_IDENTITY_CA1_CERTIFICATE);
  dds_qset_prop (qos, "dds.sec.auth.identity_certificate", "data:," TEST_IDENTITY1_CERTIFICATE);
  dds_qset_prop (qos, "dds.sec.auth.private_key", "data:," TEST_IDENTITY1_PRIVATE_KEY);
  dds_qset_prop (qos, "dds.sec.access.library.path", "dds_security_ac");
  dds_qset_prop (qos, "dds.sec.access.library.init", "init_access_control");
  dds_qset_prop (qos, "dds.sec.access.library.finalize", "finalize_access_control");
  dds_qset_prop (qos, "dds.sec.access.permissions_ca", "file:" COMMON_ETC_PATH("default_permissions_ca.pem"));
  dds_qset_prop (qos, "dds.sec.access.governance", "file:" COMMON_ETC_PATH("default_governance.p7s"));
  dds_qset_prop (qos, "dds.sec.access.permissions", "file:" COMMON_ETC_PATH("default_permissions.p7s"));
  dds_qset_prop (qos, "dds.sec.crypto.library.path", "dds_security_crypto");
  dds_qset_prop (qos, "dds.sec.crypto.library.init", "init_crypto");
  dds_qset_prop (qos, "dds.sec.crypto.library.finalize", "finalize_crypto");
  return qos;
}

/* Look up the ddsi participant for a dds_entity_t handle. */
static struct ddsi_participant *lookup_pp (dds_entity_t pp_handle)
{
  struct dds_entity *e;
  if (dds_entity_pin (pp_handle, &e) != 0)
    return NULL;
  struct ddsi_domaingv *gv = &e->m_domain->gv;
  ddsi_guid_t guid = e->m_guid;
  dds_entity_unpin (e);

  ddsi_thread_state_awake (ddsi_lookup_thread_state (), gv);
  struct ddsi_participant *pp = ddsi_entidx_lookup_participant_guid (gv->entity_index, &guid);
  ddsi_thread_state_asleep (ddsi_lookup_thread_state ());
  return pp;
}

static void mixed_pp_init (void)
{
  char *conf = ddsrt_expand_envvars (config, DDS_DOMAINID);
  g_domain = dds_create_domain (DDS_DOMAINID, conf);
  ddsrt_free (conf);
  CU_ASSERT_GT_FATAL (g_domain, 0);
}

static void mixed_pp_fini (void)
{
  if (g_domain > 0)
    CU_ASSERT_EQ (dds_delete (g_domain), DDS_RETCODE_OK);
  g_domain = 0;
}

/* The exact sequence from the report: create an unsecured participant, create a
   secure participant in the same domain, then delete the unsecured one while
   the secure one is still alive.  Before the fix the garbage collection thread
   segfaulted in ddsi_omg_security_deregister_participant(). */
CU_Test(ddssec_mixed_participant, delete_unsecured_while_secure_alive, .timeout = 30)
{
  mixed_pp_init ();

  /* 1. unsecured participant: NULL QoS means no "dds.sec." properties */
  dds_entity_t unsecured = dds_create_participant (DDS_DOMAINID, NULL, NULL);
  CU_ASSERT_GT_FATAL (unsecured, 0);

  /* 2. secure participant in the same process and domain */
  dds_qos_t *qos = secure_pp_qos ();
  dds_entity_t secure = dds_create_participant (DDS_DOMAINID, qos, NULL);
  dds_delete_qos (qos);
  CU_ASSERT_GT_FATAL (secure, 0);

  /* Precondition: the unsecured participant has no security attributes, while
     the domain-level security context is loaded because of the secure one.
     This is the state that used to be dereferenced. */
  struct ddsi_participant *pp_unsecured = lookup_pp (unsecured);
  CU_ASSERT_FATAL (pp_unsecured != NULL);
  CU_ASSERT_FATAL (pp_unsecured->sec_attr == NULL);

  struct ddsi_participant *pp_secure = lookup_pp (secure);
  CU_ASSERT_FATAL (pp_secure != NULL);
  CU_ASSERT_FATAL (pp_secure->sec_attr != NULL);

  /* 3. delete the unsecured participant while the secure one stays alive.
        This is where the GC thread used to segfault. */
  CU_ASSERT_EQ (dds_delete (unsecured), DDS_RETCODE_OK);

  /* 4. the secure participant must still be usable afterwards */
  dds_entity_t topic = dds_create_topic (secure, &SecurityCoreTests_Type1_desc, "mixed_pp_topic", NULL, NULL);
  CU_ASSERT_GT_FATAL (topic, 0);
  CU_ASSERT_EQ (dds_delete (topic), DDS_RETCODE_OK);

  /* 5. and deleting the secure participant last must also work */
  CU_ASSERT_EQ (dds_delete (secure), DDS_RETCODE_OK);

  mixed_pp_fini ();
}

/* An unsecured participant that is still alive next to a secure one must be able
   to create its own endpoints: ddsi_omg_security_check_create_topic(),
   ddsi_omg_security_check_create_writer() and
   ddsi_omg_security_check_create_reader() also look up the domain-level security
   context and then reach for pp->sec_attr, so they need the same guard. */
CU_Test(ddssec_mixed_participant, unsecured_endpoints_next_to_secure, .timeout = 30)
{
  mixed_pp_init ();

  /* the unsecured participant has to exist before security is loaded in the domain */
  dds_entity_t unsecured = dds_create_participant (DDS_DOMAINID, NULL, NULL);
  CU_ASSERT_GT_FATAL (unsecured, 0);

  dds_qos_t *qos = secure_pp_qos ();
  dds_entity_t secure = dds_create_participant (DDS_DOMAINID, qos, NULL);
  dds_delete_qos (qos);
  CU_ASSERT_GT_FATAL (secure, 0);

  struct ddsi_participant *pp_unsecured = lookup_pp (unsecured);
  CU_ASSERT_FATAL (pp_unsecured != NULL);
  CU_ASSERT_FATAL (pp_unsecured->sec_attr == NULL);

  /* topic, writer and reader on the unsecured participant */
  dds_entity_t topic = dds_create_topic (unsecured, &SecurityCoreTests_Type1_desc, "mixed_pp_unsecured_topic", NULL, NULL);
  CU_ASSERT_GT_FATAL (topic, 0);
  dds_entity_t writer = dds_create_writer (unsecured, topic, NULL, NULL);
  CU_ASSERT_GT_FATAL (writer, 0);
  dds_entity_t reader = dds_create_reader (unsecured, topic, NULL, NULL);
  CU_ASSERT_GT_FATAL (reader, 0);

  /* deleting the unsecured participant with its endpoints must not crash */
  CU_ASSERT_EQ (dds_delete (unsecured), DDS_RETCODE_OK);

  CU_ASSERT_EQ (dds_delete (secure), DDS_RETCODE_OK);

  mixed_pp_fini ();
}

/* Deleting the secure participant first, while the unsecured one is still
   alive, must work as well. */
CU_Test(ddssec_mixed_participant, delete_secure_while_unsecured_alive, .timeout = 30)
{
  mixed_pp_init ();

  dds_entity_t unsecured = dds_create_participant (DDS_DOMAINID, NULL, NULL);
  CU_ASSERT_GT_FATAL (unsecured, 0);

  dds_qos_t *qos = secure_pp_qos ();
  dds_entity_t secure = dds_create_participant (DDS_DOMAINID, qos, NULL);
  dds_delete_qos (qos);
  CU_ASSERT_GT_FATAL (secure, 0);

  CU_ASSERT_EQ (dds_delete (secure), DDS_RETCODE_OK);
  CU_ASSERT_EQ (dds_delete (unsecured), DDS_RETCODE_OK);

  mixed_pp_fini ();
}
