// Copyright(c) 2026 ZettaScale Technology and others
//
// This program and the accompanying materials are made available under the
// terms of the Eclipse Public License v. 2.0 which is available at
// http://www.eclipse.org/legal/epl-2.0, or the Eclipse Distribution License
// v. 1.0 which is available at
// http://www.eclipse.org/org/documents/edl-v10.php.
//
// SPDX-License-Identifier: EPL-2.0 OR BSD-3-Clause

#ifndef DDS_SECURITY_BUILTIN_TEST_RANDOM_HELPER_H
#define DDS_SECURITY_BUILTIN_TEST_RANDOM_HELPER_H

/* Makes OpenSSL's random number generator fail after the given number of
   successful requests. The bytes it returns until then are not random. */
void random_helper_fail_after (unsigned requests);

/* Goes back to the normal generator and returns the number of requests that
   have failed. */
unsigned random_helper_restore (void);

#endif /* DDS_SECURITY_BUILTIN_TEST_RANDOM_HELPER_H */
