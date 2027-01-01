// Copyright(c) 2026 ZettaScale Technology and others
//
// This program and the accompanying materials are made available under the
// terms of the Eclipse Public License v. 2.0 which is available at
// http://www.eclipse.org/legal/epl-2.0, or the Eclipse Distribution License
// v. 1.0 which is available at
// http://www.eclipse.org/org/documents/edl-v10.php.
//
// SPDX-License-Identifier: EPL-2.0 OR BSD-3-Clause

/* Replacing the generator is deprecated in OpenSSL 3, but still supported */
#define OPENSSL_SUPPRESS_DEPRECATED

#include <assert.h>
#include <string.h>
#include "dds/security/dds_security_api.h"
#include "dds/security/openssl_support.h"
#include "random_helper.h"

static unsigned remaining;
static unsigned failed;

static int random_bytes (unsigned char *buf, int num)
{
  if (remaining == 0)
  {
    failed++;
    return 0;
  }
  remaining--;
  memset (buf, 0x5a, (size_t) num);
  return 1;
}

static int random_status (void)
{
  return 1;
}

void random_helper_fail_after (unsigned requests)
{
  static const RAND_METHOD method = {
    .bytes = random_bytes,
    .pseudorand = random_bytes,
    .status = random_status
  };
  remaining = requests;
  failed = 0;
  int ret = RAND_set_rand_method (&method);
  assert (ret == 1);
  (void) ret;
}

unsigned random_helper_restore (void)
{
  int ret = RAND_set_rand_method (NULL);
  assert (ret == 1);
  (void) ret;
  return failed;
}
