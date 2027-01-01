// Copyright(c) 2026 ZettaScale Technology and others
//
// This program and the accompanying materials are made available under the
// terms of the Eclipse Public License v. 2.0 which is available at
// http://www.eclipse.org/legal/epl-2.0, or the Eclipse Distribution License
// v. 1.0 which is available at
// http://www.eclipse.org/org/documents/edl-v10.php.
//
// SPDX-License-Identifier: EPL-2.0 OR BSD-3-Clause

#include <string.h>

#include "dds/ddsrt/heap.h"
#include "dds/ddsrt/types.h"
#include "dds/security/dds_security_api.h"
#include "dds/security/core/dds_security_shared_secret.h"
#include "dds/security/core/dds_security_utils.h"
#include "CUnit/CUnit.h"
#include "CUnit/Test.h"
#include "common/src/loader.h"
#include "common/src/random_helper.h"

/* Keys and initialization vectors come from the random number generator. If it
   fails, nothing may be registered, because that would be with a known key. */

static struct plugins_hdl *plugins = NULL;
static dds_security_cryptography *crypto = NULL;
static DDS_Security_ParticipantCryptoHandle local_participant = DDS_SECURITY_HANDLE_NIL;
static DDS_Security_ParticipantCryptoHandle remote_participant = DDS_SECURITY_HANDLE_NIL;
static DDS_Security_DatawriterCryptoHandle local_writer = DDS_SECURITY_HANDLE_NIL;
static DDS_Security_DatareaderCryptoHandle local_reader = DDS_SECURITY_HANDLE_NIL;

static int64_t register_local_participant (DDS_Security_SecurityException *ex)
{
  DDS_Security_PropertySeq properties;
  DDS_Security_ParticipantSecurityAttributes attributes;
  memset (&properties, 0, sizeof (properties));
  memset (&attributes, 0, sizeof (attributes));
  attributes.is_rtps_protected = true;
  attributes.plugin_participant_attributes =
    DDS_SECURITY_PARTICIPANT_ATTRIBUTES_FLAG_IS_VALID |
    DDS_SECURITY_PLUGIN_PARTICIPANT_ATTRIBUTES_FLAG_IS_RTPS_ENCRYPTED |
    DDS_SECURITY_PLUGIN_PARTICIPANT_ATTRIBUTES_FLAG_IS_RTPS_AUTHENTICATED;
  return crypto->crypto_key_factory->register_local_participant (crypto->crypto_key_factory, 5, 3, &properties, &attributes, ex);
}

static int64_t register_remote_participant (DDS_Security_SecurityException *ex)
{
  DDS_Security_SharedSecretHandleImpl secret;
  DDS_Security_octet key[32];
  memset (key, 1, sizeof (key));
  memset (&secret, 2, sizeof (secret));
  secret.shared_secret = key;
  secret.shared_secret_size = (int32_t) sizeof (key);
  return crypto->crypto_key_factory->register_matched_remote_participant (crypto->crypto_key_factory, local_participant, 6, 4, (DDS_Security_SharedSecretHandle) &secret, ex);
}

static void init_endpoint_attributes (DDS_Security_EndpointSecurityAttributes *attributes)
{
  memset (attributes, 0, sizeof (*attributes));
  attributes->is_submessage_protected = true;
  attributes->is_payload_protected = true;
  attributes->plugin_endpoint_attributes =
    DDS_SECURITY_PLUGIN_ENDPOINT_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ENCRYPTED |
    DDS_SECURITY_PLUGIN_ENDPOINT_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ORIGIN_AUTHENTICATED |
    DDS_SECURITY_PLUGIN_ENDPOINT_ATTRIBUTES_FLAG_IS_PAYLOAD_ENCRYPTED;
}

static int64_t register_local_writer (DDS_Security_SecurityException *ex)
{
  DDS_Security_PropertySeq properties;
  DDS_Security_EndpointSecurityAttributes attributes;
  memset (&properties, 0, sizeof (properties));
  init_endpoint_attributes (&attributes);
  return crypto->crypto_key_factory->register_local_datawriter (crypto->crypto_key_factory, local_participant, &properties, &attributes, ex);
}

static int64_t register_local_reader (DDS_Security_SecurityException *ex)
{
  DDS_Security_PropertySeq properties;
  DDS_Security_EndpointSecurityAttributes attributes;
  memset (&properties, 0, sizeof (properties));
  init_endpoint_attributes (&attributes);
  return crypto->crypto_key_factory->register_local_datareader (crypto->crypto_key_factory, local_participant, &properties, &attributes, ex);
}

static int64_t register_remote_reader (DDS_Security_SecurityException *ex)
{
  return crypto->crypto_key_factory->register_matched_remote_datareader (crypto->crypto_key_factory, local_writer, remote_participant, DDS_SECURITY_HANDLE_NIL, false, ex);
}

static int64_t register_remote_writer (DDS_Security_SecurityException *ex)
{
  return crypto->crypto_key_factory->register_matched_remote_datawriter (crypto->crypto_key_factory, local_reader, remote_participant, DDS_SECURITY_HANDLE_NIL, ex);
}

static void suite_random_failure_init (void)
{
  DDS_Security_SecurityException ex = DDS_SECURITY_EXCEPTION_INIT;
  CU_ASSERT_NEQ_FATAL ((plugins = load_plugins (NULL, NULL, &crypto, NULL)), NULL);
  CU_ASSERT_NEQ_FATAL ((local_participant = register_local_participant (&ex)), DDS_SECURITY_HANDLE_NIL);
}

static void suite_random_failure_fini (void)
{
  DDS_Security_SecurityException ex = DDS_SECURITY_EXCEPTION_INIT;
  (void) crypto->crypto_key_factory->unregister_participant (crypto->crypto_key_factory, local_participant, &ex);
  DDS_Security_Exception_reset (&ex);
  unload_plugins (plugins);
}

/* Lets every request for random bytes fail once, and returns the handle that
   is registered when all of them succeed. */
static int64_t fail_each_request (int64_t (*register_fn) (DDS_Security_SecurityException *ex), unsigned expected_requests)
{
  int64_t handle;
  for (unsigned requests = 0; requests < expected_requests; requests++)
  {
    DDS_Security_SecurityException ex = DDS_SECURITY_EXCEPTION_INIT;
    random_helper_fail_after (requests);
    handle = register_fn (&ex);
    const unsigned failed = random_helper_restore ();
    CU_ASSERT_EQ (failed, 1);
    CU_ASSERT_EQ (handle, DDS_SECURITY_HANDLE_NIL);
    CU_ASSERT_EQ (ex.code, DDS_SECURITY_ERR_CANNOT_GENERATE_RANDOM_CODE);
    CU_ASSERT_NEQ_FATAL (ex.message, NULL);
    CU_ASSERT_STREQ (ex.message, DDS_SECURITY_ERR_CANNOT_GENERATE_RANDOM_MESSAGE);
    DDS_Security_Exception_reset (&ex);
  }

  DDS_Security_SecurityException ex = DDS_SECURITY_EXCEPTION_INIT;
  random_helper_fail_after (expected_requests);
  handle = register_fn (&ex);
  const unsigned failed = random_helper_restore ();
  CU_ASSERT_EQ (failed, 0);
  CU_ASSERT_NEQ_FATAL (handle, DDS_SECURITY_HANDLE_NIL);
  CU_ASSERT_EQ (ex.code, DDS_SECURITY_ERR_OK_CODE);
  return handle;
}

CU_Test (ddssec_builtin_random_failure, participant, .init = suite_random_failure_init, .fini = suite_random_failure_fini)
{
  DDS_Security_SecurityException ex = DDS_SECURITY_EXCEPTION_INIT;

  /* master salt and key; id and initialization vector of the session */
  int64_t handle = fail_each_request (register_local_participant, 4);
  CU_ASSERT_NEQ (crypto->crypto_key_factory->unregister_participant (crypto->crypto_key_factory, handle, &ex), false);

  /* two sessions, receiver specific key */
  handle = fail_each_request (register_remote_participant, 5);
  CU_ASSERT_NEQ (crypto->crypto_key_factory->unregister_participant (crypto->crypto_key_factory, handle, &ex), false);
}

CU_Test (ddssec_builtin_random_failure, writer, .init = suite_random_failure_init, .fini = suite_random_failure_fini)
{
  DDS_Security_SecurityException ex = DDS_SECURITY_EXCEPTION_INIT;
  CU_ASSERT_NEQ_FATAL ((remote_participant = register_remote_participant (&ex)), DDS_SECURITY_HANDLE_NIL);

  /* master salt, key and session, for the messages and for the payload */
  local_writer = fail_each_request (register_local_writer, 8);
  /* receiver specific key */
  int64_t handle = fail_each_request (register_remote_reader, 1);

  CU_ASSERT_NEQ (crypto->crypto_key_factory->unregister_datareader (crypto->crypto_key_factory, handle, &ex), false);
  CU_ASSERT_NEQ (crypto->crypto_key_factory->unregister_datawriter (crypto->crypto_key_factory, local_writer, &ex), false);
  CU_ASSERT_NEQ (crypto->crypto_key_factory->unregister_participant (crypto->crypto_key_factory, remote_participant, &ex), false);
}

CU_Test (ddssec_builtin_random_failure, reader, .init = suite_random_failure_init, .fini = suite_random_failure_fini)
{
  DDS_Security_SecurityException ex = DDS_SECURITY_EXCEPTION_INIT;
  CU_ASSERT_NEQ_FATAL ((remote_participant = register_remote_participant (&ex)), DDS_SECURITY_HANDLE_NIL);

  /* master salt, key and session */
  local_reader = fail_each_request (register_local_reader, 4);
  /* receiver specific key */
  int64_t handle = fail_each_request (register_remote_writer, 1);

  CU_ASSERT_NEQ (crypto->crypto_key_factory->unregister_datawriter (crypto->crypto_key_factory, handle, &ex), false);
  CU_ASSERT_NEQ (crypto->crypto_key_factory->unregister_datareader (crypto->crypto_key_factory, local_reader, &ex), false);
  CU_ASSERT_NEQ (crypto->crypto_key_factory->unregister_participant (crypto->crypto_key_factory, remote_participant, &ex), false);
}
