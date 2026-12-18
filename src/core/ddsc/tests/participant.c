// Copyright(c) 2006 to 2021 ZettaScale Technology and others
//
// This program and the accompanying materials are made available under the
// terms of the Eclipse Public License v. 2.0 which is available at
// http://www.eclipse.org/legal/epl-2.0, or the Eclipse Distribution License
// v. 1.0 which is available at
// http://www.eclipse.org/org/documents/edl-v10.php.
//
// SPDX-License-Identifier: EPL-2.0 OR BSD-3-Clause

#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <ctype.h>

#include "dds/dds.h"
#include "CUnit/Test.h"
#include "config_env.h"
#include "dds/version.h"
#include "dds/ddsrt/environ.h"
#include "dds/ddsrt/heap.h"
#include "dds/ddsrt/io.h"
#include "dds/ddsrt/process.h"
#include "dds/ddsrt/string.h"
#include "test_util.h"


CU_Test(ddsc_participant, create_and_delete) {

  dds_entity_t participant, participant2, participant3;

  participant = dds_create_participant (DDS_DOMAIN_DEFAULT, NULL, NULL);
  CU_ASSERT_GT_FATAL (participant, 0);

  participant2 = dds_create_participant (DDS_DOMAIN_DEFAULT, NULL, NULL);
  CU_ASSERT_GT_FATAL (participant2, 0);

  dds_delete (participant);
  dds_delete (participant2);

  participant3 = dds_create_participant (DDS_DOMAIN_DEFAULT, NULL, NULL);
  CU_ASSERT_GT_FATAL (participant3, 0);

  dds_delete (participant3);

}


/* Test for creating participant with no configuration file  */
CU_Test(ddsc_participant, create_with_no_conf_no_env)
{
  dds_entity_t participant2, participant3;
  dds_return_t status;
  dds_domainid_t valid_domain=3;
  dds_domainid_t domain_id2 = UINT32_MAX;
  dds_domainid_t domain_id3 = UINT32_MAX;
  dds_return_t status2 = DDS_RETCODE_ERROR;
  dds_return_t status3 = DDS_RETCODE_ERROR;
  struct test_saved_envvar saved_uri;

  status = test_save_envvar (&saved_uri, "CYCLONEDDS_URI");
  if (status == DDS_RETCODE_OK && !test_config_inherits_fakeudp ())
    status = ddsrt_setenv("CYCLONEDDS_URI", "");
  CU_ASSERT_EQ_FATAL (status, DDS_RETCODE_OK);

  //valid specific domain value
  participant2 = dds_create_participant (valid_domain, NULL, NULL);
  if (participant2 > 0)
    status2 = dds_get_domainid(participant2, &domain_id2);

  //DDS_DOMAIN_DEFAULT from user
  participant3 = dds_create_participant (DDS_DOMAIN_DEFAULT, NULL, NULL);
  if (participant3 > 0)
    status3 = dds_get_domainid(participant3, &domain_id3);

  if (participant2 > 0)
    dds_delete(participant2);
  if (participant3 > 0)
    dds_delete(participant3);
  const dds_return_t restore_status = test_restore_envvar (&saved_uri);

  CU_ASSERT_EQ_FATAL (restore_status, DDS_RETCODE_OK);
  CU_ASSERT_GT_FATAL (participant2, 0);
  CU_ASSERT_EQ_FATAL (status2, DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (domain_id2, valid_domain);
  CU_ASSERT_GT_FATAL (participant3, 0);
  CU_ASSERT_EQ_FATAL (status3, DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (domain_id3, valid_domain);
}


/* Test for creating participants in multiple domains with no configuration file  */
CU_Test(ddsc_participant, create_multiple_domains)
{
  dds_entity_t participant1, participant2;
  dds_return_t status;
  dds_domainid_t domain_id1 = UINT32_MAX;
  dds_domainid_t domain_id2 = UINT32_MAX;
  dds_return_t status1 = DDS_RETCODE_ERROR;
  dds_return_t status2 = DDS_RETCODE_ERROR;
  struct test_saved_envvar saved_uri;

  status = test_save_envvar (&saved_uri, "CYCLONEDDS_URI");
  CU_ASSERT_EQ_FATAL (status, DDS_RETCODE_OK);
  char *config = test_config_from_env ("<Tracing><Verbosity>finest</><OutputFile>multi-domain-1.log</></>", 1);
  status = ddsrt_setenv("CYCLONEDDS_URI", config);
  ddsrt_free (config);

  //valid specific domain value
  participant1 = status == DDS_RETCODE_OK ? dds_create_participant (1, NULL, NULL) : DDS_RETCODE_ERROR;
  if (participant1 > 0)
    status1 = dds_get_domainid(participant1, &domain_id1);

  config = test_config_from_env ("<Tracing><Verbosity>finest</><OutputFile>multi-domain-2.log</></>", 2);
  if (status == DDS_RETCODE_OK)
    status = ddsrt_setenv("CYCLONEDDS_URI", config);
  ddsrt_free (config);

  //DDS_DOMAIN_DEFAULT from user
  participant2 = status == DDS_RETCODE_OK ? dds_create_participant (2, NULL, NULL) : DDS_RETCODE_ERROR;
  if (participant2 > 0)
    status2 = dds_get_domainid(participant2, &domain_id2);

  if (participant1 > 0)
    dds_delete(participant1);
  if (participant2 > 0)
    dds_delete(participant2);
  const dds_return_t restore_status = test_restore_envvar (&saved_uri);

  CU_ASSERT_EQ_FATAL (status, DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (restore_status, DDS_RETCODE_OK);
  CU_ASSERT_GT_FATAL (participant1, 0);
  CU_ASSERT_EQ_FATAL (status1, DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (domain_id1, 1);
  CU_ASSERT_GT_FATAL (participant2, 0);
  CU_ASSERT_EQ_FATAL (status2, DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (domain_id2, 2);
}

CU_Test(ddsc_participant, auto_participant_index_zero)
{
  dds_return_t status;
  char *config = NULL;
  const unsigned port_base = 20000u + (unsigned) ((uintptr_t) ddsrt_getpid () % 1000u) * 20u;

  (void) ddsrt_asprintf (&config,
    "<General>"
    "  <AllowMulticast>false</AllowMulticast>"
    "</General>"
    "<Discovery>"
    "  <ParticipantIndex>auto</ParticipantIndex>"
    "  <MaxAutoParticipantIndex>0</MaxAutoParticipantIndex>"
    "  <Ports>"
    "    <Base>%u</Base>"
    "  </Ports>"
    "</Discovery>",
    port_base);

  char *expanded = test_config_from_env (config, 0);
  ddsrt_free (config);
  dds_entity_t domain = dds_create_domain (0, expanded);
  ddsrt_free (expanded);
  CU_ASSERT_GT_FATAL (domain, 0);

  const struct ddsi_domaingv *gv = get_domaingv (domain);
  CU_ASSERT_NEQ_FATAL (gv, NULL);
  CU_ASSERT_EQ_FATAL (gv->config.participantIndex, 0);

  status = dds_delete (domain);
  CU_ASSERT_EQ_FATAL (status, DDS_RETCODE_OK);
}


////WITH CONF

/* Test for creating participant with valid configuration file  */
CU_Test(ddsc_participant, create_with_conf_no_env) {
    dds_entity_t participant2, participant3;
    dds_return_t status;
    dds_domainid_t valid_domain=3;
    dds_domainid_t domain_id2 = UINT32_MAX;
    dds_domainid_t domain_id3 = UINT32_MAX;
    dds_return_t status2 = DDS_RETCODE_ERROR;
    dds_return_t status3 = DDS_RETCODE_ERROR;
    struct test_saved_envvar saved_uri, saved_max_participants;

    status = test_save_envvar (&saved_uri, "CYCLONEDDS_URI");
    CU_ASSERT_EQ_FATAL (status, DDS_RETCODE_OK);
    status = test_save_envvar (&saved_max_participants, "MAX_PARTICIPANTS");
    CU_ASSERT_EQ_FATAL (status, DDS_RETCODE_OK);
    // Only inherit CYCLONEDDS_URI when it selects fakeudp: anything else, such
    // as an interface selection, may conflict with the config file under test
    char *config = test_config_inherits_fakeudp () ? test_config_from_env (CONFIG_ENV_SIMPLE_UDP, valid_domain) : ddsrt_strdup (CONFIG_ENV_SIMPLE_UDP);
    status = ddsrt_setenv("CYCLONEDDS_URI", config);
    ddsrt_free (config);
    if (status == DDS_RETCODE_OK)
      status = ddsrt_setenv("MAX_PARTICIPANTS", CONFIG_ENV_MAX_PARTICIPANTS);

    const char * env_uri = NULL;
    if (status == DDS_RETCODE_OK)
      ddsrt_getenv("CYCLONEDDS_URI", &env_uri);

    //valid specific domain value
    participant2 = status == DDS_RETCODE_OK ? dds_create_participant (valid_domain, NULL, NULL) : DDS_RETCODE_ERROR;
    if (participant2 > 0)
      status2 = dds_get_domainid(participant2, &domain_id2);


    //DDS_DOMAIN_DEFAULT from the user
    participant3 = status == DDS_RETCODE_OK ? dds_create_participant (DDS_DOMAIN_DEFAULT, NULL, NULL) : DDS_RETCODE_ERROR;
    if (participant3 > 0)
      status3 = dds_get_domainid(participant3, &domain_id3);

    if (participant2 > 0)
      dds_delete(participant2);
    if (participant3 > 0)
      dds_delete(participant3);
    const dds_return_t restore_max_participants_status = test_restore_envvar (&saved_max_participants);
    const dds_return_t restore_uri_status = test_restore_envvar (&saved_uri);

    CU_ASSERT_EQ_FATAL (status, DDS_RETCODE_OK);
    CU_ASSERT_NEQ_FATAL (env_uri, NULL);
    CU_ASSERT_EQ_FATAL (restore_max_participants_status, DDS_RETCODE_OK);
    CU_ASSERT_EQ_FATAL (restore_uri_status, DDS_RETCODE_OK);
    CU_ASSERT_GT_FATAL (participant2, 0);
    CU_ASSERT_EQ_FATAL (status2, DDS_RETCODE_OK);
    CU_ASSERT_EQ_FATAL (domain_id2, valid_domain);
    CU_ASSERT_GT_FATAL (participant3, 0);
    CU_ASSERT_EQ_FATAL (status3, DDS_RETCODE_OK);
    CU_ASSERT_EQ_FATAL (domain_id3, valid_domain);
}

CU_Test(ddsc_participant_lookup, one) {

  dds_entity_t participant;
  dds_entity_t participants[3];
  dds_domainid_t domain_id;
  dds_return_t status, num_of_found_pp;
  size_t size = 3;

  /* Create a participant */
  participant = dds_create_participant (DDS_DOMAIN_DEFAULT, NULL, NULL);
  CU_ASSERT_GT_FATAL (participant, 0);

  /* Get domain id */
  status = dds_get_domainid(participant, &domain_id);
  CU_ASSERT_EQ_FATAL (status, DDS_RETCODE_OK);

  num_of_found_pp = dds_lookup_participant( domain_id, participants, size);
  CU_ASSERT_EQ_FATAL (num_of_found_pp, 1);
  CU_ASSERT_EQ_FATAL (participants[0], participant);

  dds_delete (participant);
}

CU_Test(ddsc_participant_lookup, multiple) {

  dds_entity_t participant, participant2;
  dds_entity_t participants[2];
  dds_domainid_t domain_id;
  dds_return_t status, num_of_found_pp;
  size_t size = 2;

  /* Create participants */
  participant = dds_create_participant (DDS_DOMAIN_DEFAULT, NULL, NULL);
  CU_ASSERT_GT_FATAL (participant, 0);

  participant2 = dds_create_participant (DDS_DOMAIN_DEFAULT, NULL, NULL);
  CU_ASSERT_GT_FATAL (participant2, 0);

  /* Get domain id */
  status = dds_get_domainid(participant, &domain_id);
  CU_ASSERT_EQ_FATAL (status, DDS_RETCODE_OK);

  num_of_found_pp = dds_lookup_participant( domain_id, participants, size);
  CU_ASSERT_EQ_FATAL (num_of_found_pp, 2);
  CU_ASSERT_FATAL (participants[0] == participant || participants[0] == participant2);
  CU_ASSERT_FATAL (participants[1] == participant || participants[1] == participant2);
  CU_ASSERT_NEQ_FATAL (participants[0], participants[1]);

  dds_delete (participant2);
  dds_delete (participant);
}

CU_Test(ddsc_participant_lookup, domain_children)
{
  dds_entity_t pp1 = dds_create_participant (DDS_DOMAIN_DEFAULT, NULL, NULL);
  CU_ASSERT_GT_FATAL (pp1, 0);
  dds_entity_t domain = dds_get_parent (pp1);
  CU_ASSERT_GT_FATAL (domain, 0);
  dds_domainid_t id;
  CU_ASSERT_EQ_FATAL (dds_get_domainid (domain, &id), DDS_RETCODE_OK);
  CU_ASSERT_GT_FATAL (dds_create_guardcondition (domain), 0);
  CU_ASSERT_GT_FATAL (dds_create_waitset (domain), 0);
  dds_entity_t pp2 = dds_create_participant (id, NULL, NULL);
  CU_ASSERT_GT_FATAL (pp2, 0);

  dds_entity_t found[3] = { -1, -1, -1 };
  CU_ASSERT_EQ_FATAL (dds_lookup_participant (id, NULL, 0), 2);
  CU_ASSERT_EQ_FATAL (dds_lookup_participant (id, found, 1), 2);
  CU_ASSERT (found[0] == pp1 || found[0] == pp2);
  CU_ASSERT_EQ (found[1], -1);
  CU_ASSERT_EQ_FATAL (dds_lookup_participant (id, found, 3), 2);
  CU_ASSERT ((found[0] == pp1 && found[1] == pp2) || (found[0] == pp2 && found[1] == pp1));
  CU_ASSERT_EQ (found[2], -1);

  CU_ASSERT_EQ_FATAL (dds_delete (pp1), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (dds_delete (pp2), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (dds_lookup_participant (id, found, 3), 0);
  CU_ASSERT_EQ (found[0], DDS_ENTITY_NIL);
  CU_ASSERT_EQ_FATAL (dds_delete (domain), DDS_RETCODE_OK);
}

CU_Test(ddsc_participant_lookup, array_too_small) {

  dds_entity_t participant, participant2, participant3;
  dds_entity_t participants[2];
  dds_domainid_t domain_id;
  dds_return_t status, num_of_found_pp;
  size_t size = 2;

  /* Create participants */
  participant = dds_create_participant (DDS_DOMAIN_DEFAULT, NULL, NULL);
  CU_ASSERT_GT_FATAL (participant, 0);

  participant2 = dds_create_participant (DDS_DOMAIN_DEFAULT, NULL, NULL);
  CU_ASSERT_GT_FATAL (participant2, 0);

  participant3 = dds_create_participant (DDS_DOMAIN_DEFAULT, NULL, NULL);
  CU_ASSERT_GT_FATAL (participant3, 0);

  /* Get domain id */
  status = dds_get_domainid(participant, &domain_id);
  CU_ASSERT_EQ_FATAL (status, DDS_RETCODE_OK);

  num_of_found_pp = dds_lookup_participant( domain_id, participants, size);
  CU_ASSERT_EQ_FATAL (num_of_found_pp, 3);
  CU_ASSERT_FATAL (participants[0] == participant || participants[0] == participant2 || participants[0] == participant3);
  CU_ASSERT_FATAL (participants[1] == participant || participants[1] == participant2 || participants[1] == participant3);
  CU_ASSERT_NEQ_FATAL (participants[0], participants[1]);

  dds_delete (participant3);
  dds_delete (participant2);
  dds_delete (participant);
}

CU_Test(ddsc_participant_lookup, null_zero){

  dds_entity_t participant;
  dds_domainid_t domain_id;
  dds_return_t status, num_of_found_pp;
  size_t size = 0;

  /* Create a participant */
  participant = dds_create_participant (DDS_DOMAIN_DEFAULT, NULL, NULL);
  CU_ASSERT_GT_FATAL (participant, 0);

  /* Get domain id */
  status = dds_get_domainid(participant, &domain_id);
  CU_ASSERT_EQ_FATAL (status, DDS_RETCODE_OK);

  num_of_found_pp = dds_lookup_participant( domain_id, NULL, size);
  CU_ASSERT_EQ_FATAL (num_of_found_pp, 1);

  dds_delete (participant);
}

CU_Test(ddsc_participant_lookup, null_nonzero){

  dds_entity_t participant;
  dds_domainid_t domain_id;
  dds_return_t status, num_of_found_pp;
  size_t size = 2;

  /* Create a participant */
  participant = dds_create_participant (DDS_DOMAIN_DEFAULT, NULL, NULL);
  CU_ASSERT_GT_FATAL (participant, 0);

  /* Get domain id */
  status = dds_get_domainid(participant, &domain_id);
  CU_ASSERT_EQ_FATAL (status, DDS_RETCODE_OK);

  num_of_found_pp = dds_lookup_participant( domain_id, NULL, size);
  CU_ASSERT_EQ_FATAL (num_of_found_pp, DDS_RETCODE_BAD_PARAMETER);

  dds_delete (participant);
}

CU_Test(ddsc_participant_lookup, unknown_id) {

  dds_entity_t participant;
  dds_entity_t participants[3];
  dds_domainid_t domain_id;
  dds_return_t status, num_of_found_pp;
  size_t size = 3;

  /* Create a participant */
  participant = dds_create_participant (DDS_DOMAIN_DEFAULT, NULL, NULL);
  CU_ASSERT_GT_FATAL (participant, 0);

  /* Get domain id */
  status = dds_get_domainid(participant, &domain_id);
  CU_ASSERT_EQ_FATAL (status, DDS_RETCODE_OK);
  domain_id ++;

  num_of_found_pp = dds_lookup_participant( domain_id, participants, size);
  CU_ASSERT_EQ_FATAL (num_of_found_pp, 0);

  dds_delete (participant);
}

CU_Test(ddsc_participant_lookup, none) {

  dds_entity_t participants[2] = { 1, 2 };
  dds_return_t num_of_found_pp;
  size_t size = 2;

  num_of_found_pp = dds_lookup_participant (0, participants, 0);
  CU_ASSERT_EQ_FATAL (num_of_found_pp, DDS_RETCODE_BAD_PARAMETER);
  CU_ASSERT_EQ (participants[0], 1);
  CU_ASSERT_EQ (participants[1], 2);

  num_of_found_pp = dds_lookup_participant( 0, participants, size);
  CU_ASSERT_EQ_FATAL (num_of_found_pp, 0);
  CU_ASSERT_EQ (participants[0], 0);
  CU_ASSERT_EQ (participants[1], 2);
}

CU_Test(ddsc_participant_lookup, no_more) {

  dds_entity_t participant;
  dds_entity_t participants[3];
  dds_domainid_t domain_id;
  dds_return_t status, num_of_found_pp;
  size_t size = 3;

  /* Create a participant */
  participant = dds_create_participant (DDS_DOMAIN_DEFAULT, NULL, NULL);
  CU_ASSERT_GT_FATAL (participant, 0);

  /* Get domain id */
  status = dds_get_domainid(participant, &domain_id);
  CU_ASSERT_EQ_FATAL (status, DDS_RETCODE_OK);

  dds_delete (participant);

  num_of_found_pp = dds_lookup_participant( domain_id, participants, size);
  CU_ASSERT_EQ_FATAL (num_of_found_pp, 0);
}

CU_Test(ddsc_participant_lookup, deleted) {

  dds_entity_t participant, participant2;
  dds_entity_t participants[2];
  dds_domainid_t domain_id;
  dds_return_t status, num_of_found_pp;
  size_t size = 2;

  /* Create participants */
  participant = dds_create_participant (DDS_DOMAIN_DEFAULT, NULL, NULL);
  CU_ASSERT_GT_FATAL (participant, 0);

  participant2 = dds_create_participant (DDS_DOMAIN_DEFAULT, NULL, NULL);
  CU_ASSERT_GT_FATAL (participant2, 0);

  /* Get domain id */
  status = dds_get_domainid(participant, &domain_id);
  CU_ASSERT_EQ_FATAL (status, DDS_RETCODE_OK);

  dds_delete (participant2);

  num_of_found_pp = dds_lookup_participant( domain_id, participants, size);
  CU_ASSERT_EQ_FATAL (num_of_found_pp, 1);
  CU_ASSERT_EQ_FATAL (participants[0], participant);

  dds_delete (participant);
}

static void expected_version (char *buf, size_t size)
{
  // DDS_VERSION followed by the leading 12 bytes of the commit if known
  const char *hash = DDS_GIT_HASH;
  bool hash_ok = strlen (hash) >= 24;
  for (size_t i = 0; hash_ok && i < 24; i++)
    hash_ok = isxdigit ((unsigned char) hash[i]);
  if (!hash_ok)
    (void) snprintf (buf, size, "%s", DDS_VERSION);
  else
  {
    (void) snprintf (buf, size, "%s+%.24s", DDS_VERSION, hash);
    for (char *p = buf; *p; p++)
      *p = (char) tolower ((unsigned char) *p);
  }
}

CU_Test(ddsc_participant_version_info, local)
{
  const dds_entity_t pp = dds_create_participant (DDS_DOMAIN_DEFAULT, NULL, NULL);
  CU_ASSERT_GT_FATAL (pp, 0);
  dds_guid_t guid;
  dds_return_t rc = dds_get_guid (pp, &guid);
  CU_ASSERT_EQ_FATAL (rc, DDS_RETCODE_OK);
  dds_participant_version_info_t info;
  rc = dds_get_participant_version_info (pp, &guid, &info);
  CU_ASSERT_EQ_FATAL (rc, DDS_RETCODE_OK);
  CU_ASSERT_EQ (info.vendor_id.id[0], 1);
  CU_ASSERT_EQ (info.vendor_id.id[1], 0x10);
  char exp[DDS_PARTICIPANT_VERSION_SIZE];
  expected_version (exp, sizeof (exp));
  CU_ASSERT_STREQ (info.version, exp);
  dds_delete (pp);
}

CU_Test(ddsc_participant_version_info, remote)
{
  // Two domains with the same external domain id discover each other
  const char *config = "${CYCLONEDDS_URI}${CYCLONEDDS_URI:+,}<Discovery><ExternalDomainId>0</ExternalDomainId></Discovery>";
  char *conf0 = ddsrt_expand_envvars (config, 0);
  char *conf1 = ddsrt_expand_envvars (config, 1);
  const dds_entity_t dom0 = dds_create_domain (0, conf0);
  CU_ASSERT_GT_FATAL (dom0, 0);
  const dds_entity_t dom1 = dds_create_domain (1, conf1);
  CU_ASSERT_GT_FATAL (dom1, 0);
  ddsrt_free (conf0);
  ddsrt_free (conf1);
  const dds_entity_t pp0 = dds_create_participant (0, NULL, NULL);
  CU_ASSERT_GT_FATAL (pp0, 0);
  const dds_entity_t pp1 = dds_create_participant (1, NULL, NULL);
  CU_ASSERT_GT_FATAL (pp1, 0);
  dds_guid_t guid1;
  dds_return_t rc = dds_get_guid (pp1, &guid1);
  CU_ASSERT_EQ_FATAL (rc, DDS_RETCODE_OK);

  // Look up pp1 from domain 0 until it has been discovered
  dds_participant_version_info_t info;
  const dds_time_t tend = dds_time () + DDS_SECS (5);
  while ((rc = dds_get_participant_version_info (pp0, &guid1, &info)) == DDS_RETCODE_NOT_FOUND && dds_time () < tend)
    dds_sleepfor (DDS_MSECS (10));
  CU_ASSERT_EQ_FATAL (rc, DDS_RETCODE_OK);
  CU_ASSERT_EQ (info.vendor_id.id[0], 1);
  CU_ASSERT_EQ (info.vendor_id.id[1], 0x10);
  char exp[DDS_PARTICIPANT_VERSION_SIZE];
  expected_version (exp, sizeof (exp));
  CU_ASSERT_STREQ (info.version, exp);

  // Any entity in the domain will do
  const dds_entity_t sub = dds_create_subscriber (pp0, NULL, NULL);
  CU_ASSERT_GT_FATAL (sub, 0);
  rc = dds_get_participant_version_info (sub, &guid1, &info);
  CU_ASSERT_EQ (rc, DDS_RETCODE_OK);
  rc = dds_get_participant_version_info (dom0, &guid1, &info);
  CU_ASSERT_EQ (rc, DDS_RETCODE_OK);

  // Gone once deleted
  dds_delete (pp1);
  while ((rc = dds_get_participant_version_info (pp0, &guid1, &info)) == DDS_RETCODE_OK && dds_time () < tend + DDS_SECS (5))
    dds_sleepfor (DDS_MSECS (10));
  CU_ASSERT_EQ (rc, DDS_RETCODE_NOT_FOUND);
  CU_ASSERT_STREQ (info.version, "");

  dds_delete (dom0);
  dds_delete (dom1);
}

CU_Test(ddsc_participant_version_info, errors)
{
  const dds_entity_t pp = dds_create_participant (DDS_DOMAIN_DEFAULT, NULL, NULL);
  CU_ASSERT_GT_FATAL (pp, 0);
  dds_guid_t guid;
  dds_return_t rc = dds_get_guid (pp, &guid);
  CU_ASSERT_EQ_FATAL (rc, DDS_RETCODE_OK);
  dds_participant_version_info_t info;
  CU_ASSERT_EQ (dds_get_participant_version_info (pp, NULL, &info), DDS_RETCODE_BAD_PARAMETER);
  CU_ASSERT_EQ (dds_get_participant_version_info (pp, &guid, NULL), DDS_RETCODE_BAD_PARAMETER);
  CU_ASSERT_LT (dds_get_participant_version_info (0, &guid, &info), 0);
  CU_ASSERT_EQ (dds_get_participant_version_info (DDS_CYCLONEDDS_HANDLE, &guid, &info), DDS_RETCODE_ILLEGAL_OPERATION);
  dds_guid_t unknown = guid;
  unknown.v[11] ^= 0xff;
  CU_ASSERT_EQ (dds_get_participant_version_info (pp, &unknown, &info), DDS_RETCODE_NOT_FOUND);
  dds_delete (pp);
}

CU_Test(ddsc_participant_version_info, vendor_name)
{
  CU_ASSERT_STREQ (dds_vendor_name ((dds_vendorid_t) { { 1, 0x10 } }), "Eclipse Cyclone DDS");
  CU_ASSERT_STREQ (dds_vendor_name ((dds_vendorid_t) { { 1, 0x01 } }), "RTI Connext DDS");
  CU_ASSERT_STREQ (dds_vendor_name ((dds_vendorid_t) { { 1, 0x0f } }), "eProsima Fast DDS");
  CU_ASSERT_STREQ (dds_vendor_name ((dds_vendorid_t) { { 1, 0x1c } }), "Hanwha Systems SmartDDS");
  CU_ASSERT (dds_vendor_name ((dds_vendorid_t) { { 0, 0 } }) == NULL);
  CU_ASSERT (dds_vendor_name ((dds_vendorid_t) { { 1, 0x15 } }) == NULL);
  CU_ASSERT (dds_vendor_name ((dds_vendorid_t) { { 1, 0xff } }) == NULL);
  CU_ASSERT (dds_vendor_name ((dds_vendorid_t) { { 2, 0x10 } }) == NULL);
}
