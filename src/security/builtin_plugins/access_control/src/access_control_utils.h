// Copyright(c) 2006 to 2020 ZettaScale Technology and others
//
// This program and the accompanying materials are made available under the
// terms of the Eclipse Public License v. 2.0 which is available at
// http://www.eclipse.org/legal/epl-2.0, or the Eclipse Distribution License
// v. 1.0 which is available at
// http://www.eclipse.org/org/documents/edl-v10.php.
//
// SPDX-License-Identifier: EPL-2.0 OR BSD-3-Clause

#ifndef ACCESS_CONTROL_UTILS_H
#define ACCESS_CONTROL_UTILS_H

#include "dds/ddsrt/types.h"
#include "dds/security/export.h"
#include "dds/security/dds_security_api.h"
#include "dds/security/openssl_support.h"
#if OPENSSL_VERSION_NUMBER < 0x30000000L
#include <openssl/engine.h>
#else
#include <openssl/provider.h>
#endif
#include <openssl/store.h>

#define DDS_ACCESS_CONTROL_PLUGIN_CONTEXT "Access Control"

bool ac_X509_certificate_read(const char *data, X509 **x509Cert, DDS_Security_SecurityException *ex);
bool ac_X509_certificate_from_data(const char *data, int len, X509 **x509Cert, DDS_Security_SecurityException *ex);
char *ac_get_certificate_subject_name(X509 *cert, DDS_Security_SecurityException *ex);
bool ac_PKCS7_document_check(const char *data, size_t len, X509 *cert, char **document, DDS_Security_SecurityException *ex);
SECURITY_EXPORT bool ac_check_subjects_are_equal(const char *permissions_sn, const char *identity_sn);
bool ac_X509_certificate_check_validity(const X509 *cert, DDS_Security_SecurityException *ex);
dds_time_t ac_X509_certificate_expiry(const X509 *cert);

/* Whether some partition name matches both the pattern rule_pat (from a permissions
   document, using the syntax of ac_fnmatch) and the partition (from a partition QoS,
   in which "*" and "?" are wildcards) */
SECURITY_EXPORT bool ac_partition_pattern_intersects (const char *rule_pat, const char *partition);

/* Whether all partition names matching the partition (from a partition QoS, in which
   "*" and "?" are wildcards) also match at least one of the nrules patterns in rule_pats
   (from a permissions document). The patterns are considered together: "?" and "??*"
   contain "?*". May return false if determining it is too much work, which requires
   unusual patterns. */
SECURITY_EXPORT bool ac_partition_patterns_contain (size_t nrules, const char * const *rule_pats, const char *partition);
size_t ac_regular_file_size(const char *filename);
SECURITY_EXPORT bool ac_fnmatch(const char* pattern, const char* string);

#endif /* ACCESS_CONTROL_UTILS_H */
