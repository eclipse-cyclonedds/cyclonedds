// Copyright(c) 2006 to 2020 ZettaScale Technology and others
//
// This program and the accompanying materials are made available under the
// terms of the Eclipse Public License v. 2.0 which is available at
// http://www.eclipse.org/legal/epl-2.0, or the Eclipse Distribution License
// v. 1.0 which is available at
// http://www.eclipse.org/org/documents/edl-v10.php.
//
// SPDX-License-Identifier: EPL-2.0 OR BSD-3-Clause

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <sys/stat.h>

#include "dds/ddsrt/heap.h"
#include "dds/ddsrt/misc.h"
#include "dds/ddsrt/string.h"
#include "dds/ddsrt/time.h"
#include "dds/ddsrt/types.h"
#include "dds/security/dds_security_api.h"
#include "dds/security/core/dds_security_utils.h"
#include "dds/security/openssl_support.h"
#include "access_control_utils.h"

#define SEQ_ERR -1
#define SEQ_NOMATCH 0
#define SEQ_MATCH 1

static bool load_X509_certificate_from_bio (BIO *bio, X509 **x509Cert, DDS_Security_SecurityException *ex)
{
  assert(x509Cert);
  if (!(*x509Cert = PEM_read_bio_X509(bio, NULL, NULL, NULL)))
  {
    DDS_Security_Exception_set_with_openssl_error(ex, DDS_ACCESS_CONTROL_PLUGIN_CONTEXT, DDS_SECURITY_ERR_INVALID_CERTIFICATE_CODE, 0, DDS_SECURITY_ERR_INVALID_CERTICICATE_MESSAGE ": ");
    return false;
  }
  return true;
}

static BIO *load_file_into_BIO (const char *filename, DDS_Security_SecurityException *ex)
{
  // File BIOs exist so one doesn't have to do all this, but it requires an application
  // on Windows that linked OpenSSL via a DLL to incorporate OpenSSL's applink.c, and
  // that is too onerous a requirement.
  BIO *bio;
  FILE *fp;
  size_t remain, n;
  char tmp[512];

  // One can fopen() a directory, after which the calls to fread() fail and the function
  // sets an error code different from the expected one in `ex`.  This check solves that,
  // and given that it gets us the size, we can use that afterward to limit how much we
  // try to read.
  if ((remain = ac_regular_file_size(filename)) == 0)
  {
    DDS_Security_Exception_set (ex, DDS_ACCESS_CONTROL_PLUGIN_CONTEXT, DDS_SECURITY_ERR_INVALID_FILE_PATH_CODE, DDS_SECURITY_VALIDATION_FAILED, "load_file_into_BIO: " DDS_SECURITY_ERR_INVALID_FILE_PATH_MESSAGE, filename);
    return NULL;
  }

  if ((bio = BIO_new (BIO_s_mem ())) == NULL)
  {
    DDS_Security_Exception_set_with_openssl_error (ex, DDS_ACCESS_CONTROL_PLUGIN_CONTEXT, DDS_SECURITY_ERR_ALLOCATION_FAILED_CODE, DDS_SECURITY_VALIDATION_FAILED, "load_file_into_BIO: BIO_new_mem (BIO_s_mem ()): ");
    return NULL;
  }

  DDSRT_WARNING_MSVC_OFF(4996);
  if ((fp = fopen(filename, "r")) == NULL)
  {
    DDS_Security_Exception_set (ex, DDS_ACCESS_CONTROL_PLUGIN_CONTEXT, DDS_SECURITY_ERR_INVALID_FILE_PATH_CODE, DDS_SECURITY_VALIDATION_FAILED, "load_file_into_BIO: " DDS_SECURITY_ERR_INVALID_FILE_PATH_MESSAGE, filename);
    goto err_fopen;
  }
  DDSRT_WARNING_MSVC_ON(4996);

  // Try reading before testing remain: that way the EOF flag will always get set
  // if indeed we do read to the end of the file
  while (!(feof (fp) || ferror (fp)) && (n = fread (tmp, 1, sizeof (tmp), fp)) > 0 && remain > 0)
  {
    if (!BIO_write (bio, tmp, (int) n))
    {
      DDS_Security_Exception_set_with_openssl_error (ex, DDS_ACCESS_CONTROL_PLUGIN_CONTEXT, DDS_SECURITY_ERR_UNDEFINED_CODE, DDS_SECURITY_VALIDATION_FAILED, "load_X509_certificate_from_file: failed to append data to BIO: ");
      goto err_bio_write;
    }
    // protect against truncation while reading
    remain -= (n <= remain) ? n : remain;
  }
  if (!feof (fp) || ferror (fp))
  {
    DDS_Security_Exception_set (ex, DDS_ACCESS_CONTROL_PLUGIN_CONTEXT, DDS_SECURITY_ERR_UNDEFINED_CODE, DDS_SECURITY_VALIDATION_FAILED, "load_X509_certificate_from_file: read from file failed");
    goto err_fread;
  }
  fclose (fp);
  return bio;

 err_fread:
 err_bio_write:
  fclose (fp);
 err_fopen:
  BIO_free (bio);
  return NULL;
}

bool ac_X509_certificate_from_data(const char *data, int len, X509 **x509Cert, DDS_Security_SecurityException *ex)
{
  BIO *bio;
  assert(data);
  assert(len >= 0);
  assert(x509Cert);
  if (!(bio = BIO_new_mem_buf((void *)data, len)))
  {
    DDS_Security_Exception_set_with_openssl_error(ex, DDS_ACCESS_CONTROL_PLUGIN_CONTEXT, DDS_SECURITY_ERR_UNDEFINED_CODE, DDS_SECURITY_VALIDATION_FAILED, "BIO_new_mem_buf failed: ");
    return false;
  }
  else
  {
    const bool result = load_X509_certificate_from_bio (bio, x509Cert, ex);
    BIO_free(bio);
    return result;
  }
}

static bool ac_X509_certificate_from_file(const char *filename, X509 **x509Cert, DDS_Security_SecurityException *ex)
{
  assert(filename);
  assert(x509Cert);

  BIO *bio;
  if ((bio = load_file_into_BIO (filename, ex)) == NULL)
    return false;
  else
  {
    const bool result = load_X509_certificate_from_bio (bio, x509Cert, ex);
    BIO_free(bio);
    return result;
  }
}

#if OPENSSL_VERSION_NUMBER < 0x30000000L
static bool ac_X509_certificate_from_pkcs11(const char *uri, X509 **x509Cert, DDS_Security_SecurityException *ex)
{
  ENGINE *engine;
   struct {
     const char *cert_id;
     X509 *cert;
   } parms;

   if (!(engine = ENGINE_by_id("pkcs11"))) {
     DDS_Security_Exception_set(ex, DDS_ACCESS_CONTROL_PLUGIN_CONTEXT, DDS_SECURITY_ERR_UNDEFINED_CODE, DDS_SECURITY_VALIDATION_FAILED, "Failed to find pkcs11 engine");
     return false;
   }

   parms.cert_id = uri;
   parms.cert = NULL;
   if (!ENGINE_ctrl_cmd(engine, "LOAD_CERT_CTRL", 0, &parms, NULL, 1))
   {
     DDS_Security_Exception_set_with_openssl_error(ex, DDS_ACCESS_CONTROL_PLUGIN_CONTEXT, DDS_SECURITY_ERR_UNDEFINED_CODE, DDS_SECURITY_VALIDATION_FAILED, "Failed to get certificate from pkcs11 engine: ");
     goto err_or_ok;
   }
   *x509Cert = parms.cert;

err_or_ok:
   ENGINE_free(engine);
   return (parms.cert ? true : false);
}
#else
static bool ac_X509_certificate_from_pkcs11(const char *uri, X509 **x509Cert, DDS_Security_SecurityException *ex)
{
  OSSL_STORE_CTX *store_ctx = NULL;
  OSSL_STORE_INFO *store_info = NULL;
  X509 *cert = NULL;
  assert(uri);
  assert(x509Cert);

  if (!(store_ctx = OSSL_STORE_open(uri, NULL, NULL, NULL, NULL)))
  {
    DDS_Security_Exception_set_with_openssl_error(ex, DDS_ACCESS_CONTROL_PLUGIN_CONTEXT, DDS_SECURITY_ERR_UNDEFINED_CODE, DDS_SECURITY_VALIDATION_FAILED, "Failed to open OSSL_STORE: ");
    return false;
  }

  while (!cert)
  {
    if ((store_info = OSSL_STORE_load(store_ctx)))
    {
      if (OSSL_STORE_INFO_get_type(store_info) == OSSL_STORE_INFO_CERT)
        *x509Cert = cert = OSSL_STORE_INFO_get1_CERT(store_info);
      OSSL_STORE_INFO_free(store_info);
    }
    else if (OSSL_STORE_error(store_ctx))
    {
      DDS_Security_Exception_set_with_openssl_error(ex, DDS_ACCESS_CONTROL_PLUGIN_CONTEXT, DDS_SECURITY_ERR_UNDEFINED_CODE, DDS_SECURITY_VALIDATION_FAILED, "Failed to load OSSL_STORE: ");
      break;
    }
    else
    {
      DDS_Security_Exception_set(ex, DDS_ACCESS_CONTROL_PLUGIN_CONTEXT, DDS_SECURITY_ERR_UNDEFINED_CODE, DDS_SECURITY_VALIDATION_FAILED, "Failed to find certificate");
      break;
    }
  }
  OSSL_STORE_close(store_ctx);

  return (cert != NULL);
}
#endif

bool ac_X509_certificate_read(const char *data, X509 **x509Cert, DDS_Security_SecurityException *ex)
{
  bool result = false;
  char *contents = NULL;
  assert(data);
  assert(x509Cert);

  switch (DDS_Security_get_conf_item_type(data, &contents))
  {
  case DDS_SECURITY_CONFIG_ITEM_PREFIX_FILE:
    result = ac_X509_certificate_from_file(contents, x509Cert, ex);
    break;
  case DDS_SECURITY_CONFIG_ITEM_PREFIX_DATA:
    result = ac_X509_certificate_from_data(contents, (int)strlen(contents), x509Cert, ex);
    break;
  case DDS_SECURITY_CONFIG_ITEM_PREFIX_PKCS11:
    result = ac_X509_certificate_from_pkcs11(data, x509Cert, ex);
    break;
  default:
    DDS_Security_Exception_set(
        ex, DDS_ACCESS_CONTROL_PLUGIN_CONTEXT, DDS_SECURITY_ERR_CERTIFICATE_TYPE_NOT_SUPPORTED_CODE, 0,
        DDS_SECURITY_ERR_CERTIFICATE_TYPE_NOT_SUPPORTED_MESSAGE);
    break;
  }
  ddsrt_free(contents);
  return result;
}

char *ac_get_certificate_subject_name(X509 *cert, DDS_Security_SecurityException *ex)
{
  const X509_NAME *name;
  BIO *bio;
  char *subject = NULL;
  char *pmem;
  size_t sz;
  assert(cert);
  if (!(bio = BIO_new(BIO_s_mem())))
  {
    DDS_Security_Exception_set_with_openssl_error(ex, DDS_ACCESS_CONTROL_PLUGIN_CONTEXT, DDS_SECURITY_ERR_ALLOCATION_FAILED_CODE, 0, DDS_SECURITY_ERR_ALLOCATION_FAILED_MESSAGE ": ");
    goto err_bio_alloc;
  }
  if (!(name = X509_get_subject_name(cert)))
  {
    DDS_Security_Exception_set_with_openssl_error(ex, DDS_ACCESS_CONTROL_PLUGIN_CONTEXT, DDS_SECURITY_ERR_INVALID_SUBJECT_NAME_CODE, 0, DDS_SECURITY_ERR_INVALID_SUBJECT_NAME_MESSAGE ": ");
    goto err_get_subject;
  }

  /* TODO: check if this is the correct format of the subject name: check spec */
  X509_NAME_print_ex(bio, name, 0, XN_FLAG_RFC2253);

  sz = (size_t) BIO_get_mem_data(bio, &pmem);
  subject = ddsrt_malloc(sz + 1);

  if (BIO_gets(bio, subject, (int)sz + 1) < 0)
  {
    DDS_Security_Exception_set_with_openssl_error(ex, DDS_ACCESS_CONTROL_PLUGIN_CONTEXT, DDS_SECURITY_ERR_INVALID_SUBJECT_NAME_CODE, 0, DDS_SECURITY_ERR_INVALID_SUBJECT_NAME_MESSAGE ": ");
    ddsrt_free(subject);
    subject = NULL;
  }
  BIO_free(bio);
  return subject;

err_get_subject:
  BIO_free(bio);
err_bio_alloc:
  return NULL;
}

static bool PKCS7_document_from_data(const char *data, size_t len, PKCS7 **p7, BIO **bcont, DDS_Security_SecurityException *ex)
{
  BIO *bio;
  assert(data);
  assert(p7);
  assert(bcont);

  *bcont = NULL;
  assert (len < INT32_MAX);
  if ((bio = BIO_new_mem_buf((void *)data, (int)len)) == NULL)
  {
    DDS_Security_Exception_set_with_openssl_error(ex, DDS_ACCESS_CONTROL_PLUGIN_CONTEXT, DDS_SECURITY_ERR_ALLOCATION_FAILED_CODE, 0, DDS_SECURITY_ERR_ALLOCATION_FAILED_MESSAGE ": ");
    return false;
  }
  if ((*p7 = SMIME_read_PKCS7(bio, bcont)) == NULL)
  {
    DDS_Security_Exception_set_with_openssl_error(ex, DDS_ACCESS_CONTROL_PLUGIN_CONTEXT, DDS_SECURITY_ERR_INVALID_SMIME_DOCUMENT_CODE, 0, DDS_SECURITY_ERR_INVALID_SMIME_DOCUMENT_MESSAGE ": ");
    BIO_free(bio);
    return false;
  }
  BIO_free(bio);
  return true;
}

bool ac_X509_certificate_check_validity(const X509 *cert, DDS_Security_SecurityException *ex)
{
  if (X509_cmp_current_time (X509_get0_notBefore (cert)) >= 0)
  {
    DDS_Security_Exception_set(ex, DDS_ACCESS_CONTROL_PLUGIN_CONTEXT, DDS_SECURITY_ERR_CERT_STARTDATE_IN_FUTURE_CODE, 0, DDS_SECURITY_ERR_CERT_STARTDATE_IN_FUTURE_MESSAGE);
    return false;
  }
  if (X509_cmp_current_time (X509_get0_notAfter (cert)) <= 0)
  {
    DDS_Security_Exception_set(ex, DDS_ACCESS_CONTROL_PLUGIN_CONTEXT, DDS_SECURITY_ERR_CERT_EXPIRED_CODE, 0, DDS_SECURITY_ERR_CERT_EXPIRED_MESSAGE);
    return false;
  }
  return true;
}

dds_time_t ac_X509_certificate_expiry(const X509 *cert)
{
  // Certificate times are in whole seconds, so take the difference with the current time
  // rounded down to a second: otherwise the result is up to 1s too late and depends on
  // when it is computed
  int days = 0, seconds = 0;
  const int64_t now = dds_time () / DDS_NSECS_IN_SEC;
  ASN1_TIME *asn1_now = ASN1_TIME_set (NULL, (time_t) now);
  const int ok = (asn1_now != NULL) && ASN1_TIME_diff (&days, &seconds, asn1_now, X509_get0_notAfter (cert)) == 1;
  ASN1_TIME_free (asn1_now);
  if (!ok)
    return DDS_TIME_INVALID;
  const int64_t expiry = now + (int64_t) days * 86400 + seconds;
  if (expiry <= now)
    return now * DDS_NSECS_IN_SEC;
  else if (expiry >= INT64_MAX / DDS_NSECS_IN_SEC)
    return DDS_NEVER;
  else
    return expiry * DDS_NSECS_IN_SEC;
}

static bool PKCS7_document_verify(PKCS7 *p7, X509 *cert, BIO *inbio, BIO **outbio, DDS_Security_SecurityException *ex)
{
  bool result = false;
  STACK_OF(X509) *certStack = NULL;

  assert(p7);
  assert(cert);
  assert(inbio);
  assert(outbio);

  // The document is signed by the permissions CA itself, which is trusted without
  // building a chain (PKCS7_NOVERIFY), so its validity period must be checked here
  if (!ac_X509_certificate_check_validity(cert, ex))
  {
    *outbio = NULL;
    return false;
  }

  if ((*outbio = BIO_new(BIO_s_mem())) == NULL)
    DDS_Security_Exception_set_with_openssl_error(ex, DDS_ACCESS_CONTROL_PLUGIN_CONTEXT, DDS_SECURITY_ERR_ALLOCATION_FAILED_CODE, 0, DDS_SECURITY_ERR_ALLOCATION_FAILED_MESSAGE ": ");
  else if ((certStack = sk_X509_new_null()) == NULL)
    DDS_Security_Exception_set_with_openssl_error(ex, DDS_ACCESS_CONTROL_PLUGIN_CONTEXT, DDS_SECURITY_ERR_ALLOCATION_FAILED_CODE, 0, DDS_SECURITY_ERR_ALLOCATION_FAILED_MESSAGE ": ");
  else
  {
    sk_X509_push(certStack, cert);
    if (PKCS7_verify(p7, certStack, NULL, inbio, *outbio, PKCS7_TEXT | PKCS7_NOVERIFY | PKCS7_NOINTERN) != 1)
      DDS_Security_Exception_set_with_openssl_error(ex, DDS_ACCESS_CONTROL_PLUGIN_CONTEXT, DDS_SECURITY_ERR_INVALID_SMIME_DOCUMENT_CODE, 0, DDS_SECURITY_ERR_INVALID_SMIME_DOCUMENT_MESSAGE ": ");
    else
      result = true;
  }
  if (certStack)
      sk_X509_free(certStack);
  if (!result && *outbio)
  {
    BIO_free(*outbio);
    *outbio = NULL;
  }
  return result;
}

bool ac_PKCS7_document_check(const char *data, size_t len, X509 *cert, char **document, DDS_Security_SecurityException *ex)
{
  bool result = false;
  PKCS7 *p7;
  BIO *bcont, *bdoc;
  char *pmem;
  size_t sz;

  assert(data);
  assert(cert);
  assert(document);

  if (!PKCS7_document_from_data(data, len, &p7, &bcont, ex))
    goto err_read_data;

  if (!PKCS7_document_verify(p7, cert, bcont, &bdoc, ex))
    goto err_verify;

  sz = (size_t) BIO_get_mem_data(bdoc, &pmem);
  *document = ddsrt_malloc(sz + 1);
  memcpy(*document, pmem, sz);
  (*document)[sz] = '\0';
  result = true;
  BIO_free(bdoc);

err_verify:
  PKCS7_free(p7);
  BIO_free(bcont);
err_read_data:
  return result;
}

static bool add_name_value_property(char *tok, DDS_Security_PropertySeq *properties)
{
  char *name = ddsrt_strsep (&tok, "=");
  name = ddsrt_str_trim_ord_space(name);
  tok = ddsrt_str_trim_ord_space(tok);
  if (name == NULL || strlen(name) == 0 || tok == NULL || properties->_length >= properties->_maximum)
    return false;
  properties->_buffer[properties->_length].name = ddsrt_strdup(name);
  properties->_buffer[properties->_length].value = ddsrt_strdup(tok);
  properties->_length++;
  return true;
}

static bool string_to_properties(const char *str, DDS_Security_PropertySeq *properties)
{
  char *copy = ddsrt_strdup (str), *cursor = copy, *tok;
  while ((tok = ddsrt_strsep (&cursor, ",/|")) != NULL)
  {
    if (strlen(tok) == 0)
      continue;
    if (!add_name_value_property(tok, properties))
    {
      ddsrt_free (copy);
      return false;
    }
  }
  ddsrt_free (copy);
  return true;
}

// The subject name of a certificate is in the RFC 2253 format, in which only an
// unescaped comma separates the attributes: other characters, such as "/" and "|",
// are part of the value and an empty attribute is invalid
static bool rfc2253_to_properties(const char *str, DDS_Security_PropertySeq *properties)
{
  bool result = true;
  char *copy = ddsrt_strdup (str), *tok = copy;
  for (char *c = copy; result; c++)
  {
    if (*c == '\\' && c[1] != '\0')
      c++;
    else if (*c == ',' || *c == '\0')
    {
      const bool last = (*c == '\0');
      *c = '\0';
      result = add_name_value_property(tok, properties);
      if (last)
        break;
      tok = c + 1;
    }
  }
  ddsrt_free (copy);
  return result;
}

bool ac_check_subjects_are_equal(const char *permissions_sn, const char *identity_sn)
{
  // Both subject names must consist of the same attributes: every attribute of one
  // must match a distinct attribute of the other, independent of the order. Checking
  // only that every attribute of the identity occurs in the permissions grant would
  // allow a certificate with a subset of the attributes (or with duplicates of some
  // attribute) to match a grant meant for a different subject.
  bool result = false;
  bool *matched = NULL;
  DDS_Security_PropertySeq prop_pmsn, prop_idsn;
  prop_pmsn._length = prop_idsn._length = 0;
  prop_pmsn._maximum = prop_idsn._maximum = 20;
  prop_pmsn._buffer = ddsrt_malloc(prop_pmsn._maximum * sizeof(DDS_Security_Property_t));
  prop_idsn._buffer = ddsrt_malloc(prop_idsn._maximum * sizeof(DDS_Security_Property_t));

  if (!string_to_properties(permissions_sn, &prop_pmsn) || !rfc2253_to_properties(identity_sn, &prop_idsn))
    goto check_subj_equal_failed;
  if (prop_pmsn._length == 0 || prop_pmsn._length != prop_idsn._length)
    goto check_subj_equal_failed;

  matched = ddsrt_malloc (prop_pmsn._length * sizeof (*matched));
  for (uint32_t i = 0; i < prop_pmsn._length; i++)
    matched[i] = false;
  for (uint32_t i = 0; i < prop_idsn._length; i++)
  {
    uint32_t j;
    for (j = 0; j < prop_pmsn._length; j++)
    {
      if (!matched[j] &&
          strcmp (prop_idsn._buffer[i].name, prop_pmsn._buffer[j].name) == 0 &&
          strcmp (prop_idsn._buffer[i].value, prop_pmsn._buffer[j].value) == 0)
        break;
    }
    if (j == prop_pmsn._length)
      goto check_subj_equal_failed;
    matched[j] = true;
  }
  result = true;

check_subj_equal_failed:
  ddsrt_free(matched);
  DDS_Security_PropertySeq_deinit(&prop_pmsn);
  DDS_Security_PropertySeq_deinit(&prop_idsn);
  return result;
}

size_t ac_regular_file_size(const char *filename)
{
  if (filename)
  {
#if _WIN32
    struct _stat stat_info;
    if (_stat (filename, &stat_info) == 0)
      if (stat_info.st_mode & _S_IFREG)
        return (size_t) stat_info.st_size;
#else
    struct stat stat_info;
    if (stat (filename, &stat_info) == 0)
      if (S_ISREG(stat_info.st_mode))
        return (size_t) stat_info.st_size;
#endif
  }
  return 0;
}

static int sequencematch(const char *pat, char c, char **new_pat)
{
  char patc = *pat;
  char rpatc;
  const bool neg = (patc == '!');
  bool m = false;

  if (neg)
    ++pat;
  for (patc = *pat; patc != ']'; pat++)
  {
    patc = *pat;
    if (patc == '\0')
      return SEQ_ERR;
    if (*(pat + 1) == '-')
    {
      rpatc = *(pat + 2);
      if (rpatc == '\0' || rpatc == ']')
        return SEQ_ERR;
      if ((uint8_t)patc <= (uint8_t)c && (uint8_t)c <= (uint8_t)rpatc)
        m = true;
      pat += 2;
    }
    else if (patc == c)
      m = true;
  }
  *new_pat = (char *) pat;
  return (m != neg) ? SEQ_MATCH : SEQ_NOMATCH;
}

bool ac_fnmatch(const char* pat, const char* str)
{
  char patc;
  bool ret;
  char *new_pat;

  assert(pat != NULL);
  assert(str != NULL);

  for (;;)
  {
    switch (patc = *pat++)
    {
    case '\0':
      return (*str == '\0');
    case '?':
      if (*str == '\0')
        return false;
      ++str;
      break;
    case '*':
      patc = *pat;
      while (patc == '*')
        patc = *++pat;
      if (patc == '\0')
        return true;
      while (*str != '\0')
      {
        // Recursive call only after consuming some pattern and therefore not infinite
        // Moreover, preceding loop guarantees that the recursive call doesn't start with '*'
        // The assert makes a false positive warning from the gcc 14.1 analyzer go away
        assert(*pat != '*');
        ret = ac_fnmatch(pat, str);
        if (ret)
          return true;
        ++str;
      }
      return false;
      break;
    case '[':
      if (*str == '\0')
        return false;
      switch (sequencematch(pat, *str, &new_pat))
      {
      case SEQ_MATCH:
        pat = new_pat;
        ++str;
        break;
      case SEQ_NOMATCH:
      case SEQ_ERR:
        return false;
      }
      break;
    default: /* Regular character */
      if (*str != patc)
        return false;
      str++;
      break;
    }
  }
}

// Partition patterns: a token is a literal character, "?", "*" or (in a permissions
// document only) a character class
enum ppat_kind { PPAT_LIT, PPAT_ANY, PPAT_STAR, PPAT_CLASS, PPAT_NONE };
struct ppat_token {
  enum ppat_kind kind;
  char c;               // PPAT_LIT
  const char *cls;      // PPAT_CLASS: first character after the "["
};

// Tokenizes a pattern, with "allow_class" set it uses the syntax of ac_fnmatch, else
// that of the partition matching in DDSI ("*" and "?" are the only special characters).
// A sequence of "*" and "?" is normalized to all "?" followed by a single "*" (if
// there is any "*"), which doesn't change the set of matching strings.
static bool ppat_class_matches (const struct ppat_token *t, char c)
{
  char *end;
  return sequencematch (t->cls, c, &end) == SEQ_MATCH;
}

static struct ppat_token *ppat_tokenize (const char *pat, bool allow_class, size_t *ntokens)
{
  struct ppat_token *ts = ddsrt_malloc ((strlen (pat) + 1) * sizeof (*ts));
  size_t n = 0;
  while (*pat)
  {
    if (*pat == '*' || *pat == '?')
    {
      bool star = false;
      for (; *pat == '*' || *pat == '?'; pat++)
      {
        if (*pat == '*')
          star = true;
        else
          ts[n++] = (struct ppat_token) { .kind = PPAT_ANY };
      }
      if (star)
        ts[n++] = (struct ppat_token) { .kind = PPAT_STAR };
    }
    else if (*pat == '[' && allow_class)
    {
      char *end;
      if (sequencematch (pat + 1, 0, &end) == SEQ_ERR)
      {
        // ac_fnmatch fails on reaching an invalid class, i.e., it matches no character
        ts[n++] = (struct ppat_token) { .kind = PPAT_NONE };
        break;
      }
      ts[n] = (struct ppat_token) { .kind = PPAT_CLASS, .cls = pat + 1 };
      // a class that matches no character at all can't match anything
      bool empty = true;
      for (int c = 1; c < 256 && empty; c++)
        if (ppat_class_matches (&ts[n], (char) c))
          empty = false;
      if (empty)
        ts[n].kind = PPAT_NONE;
      n++;
      pat = end;
    }
    else
    {
      ts[n++] = (struct ppat_token) { .kind = PPAT_LIT, .c = *pat++ };
    }
  }
  *ntokens = n;
  return ts;
}

// Whether there is a single character matching both rule token r and partition token p
// (neither of which is "*"), errs on the side of "true" for a character class and "?"
static bool ppat_char_intersects (const struct ppat_token *r, const struct ppat_token *p)
{
  if (r->kind == PPAT_NONE)
    return false;
  if (r->kind == PPAT_ANY || p->kind == PPAT_ANY)
    return true;
  assert (p->kind == PPAT_LIT);
  return (r->kind == PPAT_LIT) ? (r->c == p->c) : ppat_class_matches (r, p->c);
}

// Whether all characters matching partition token p also match rule token r (neither
// of which is "*"), errs on the side of "false" for a character class and "?"
static bool ppat_char_covers (const struct ppat_token *r, const struct ppat_token *p)
{
  switch (r->kind)
  {
    case PPAT_ANY: return true;
    case PPAT_LIT: return p->kind == PPAT_LIT && r->c == p->c;
    case PPAT_CLASS: return p->kind == PPAT_LIT && ppat_class_matches (r, p->c);
    default: return false;
  }
}

enum ppat_op { PPAT_INTERSECTS, PPAT_CONTAINS };

// Dynamic programming over the suffixes of the tokenized rule and partition patterns,
// cur[j] (next[j]) is the result for rule suffix i (i+1) and partition suffix j.
static bool ppat_eval (const char *rule_pat, const char *partition, enum ppat_op op)
{
  size_t n, m;
  struct ppat_token *r = ppat_tokenize (rule_pat, true, &n);
  struct ppat_token *p = ppat_tokenize (partition, false, &m);
  bool *next = ddsrt_malloc ((m + 1) * sizeof (*next));
  bool *cur = ddsrt_malloc ((m + 1) * sizeof (*cur));
  for (size_t i = n + 1; i-- > 0; )
  {
    for (size_t j = m + 1; j-- > 0; )
    {
      const bool rstar = (i < n && r[i].kind == PPAT_STAR);
      const bool pstar = (j < m && p[j].kind == PPAT_STAR);
      bool res;
      if (op == PPAT_INTERSECTS)
      {
        // some string matches both
        res = (i == n && j == m);
        if (rstar) // "*" matching nothing, or a character matched by p[j] and possibly more
          res = res || next[j] || (j < m && !pstar && cur[j + 1]);
        if (pstar) // "*" matching nothing, or a character matched by r[i] and possibly more
          res = res || cur[j + 1] || (i < n && !rstar && r[i].kind != PPAT_NONE && next[j]);
        if (i < n && j < m && !rstar && !pstar)
          res = res || (ppat_char_intersects (&r[i], &p[j]) && next[j + 1]);
      }
      else
      {
        // all strings matching the partition match the rule
        if (i == n)
          res = (j == m);
        else if (rstar) // "*" covering nothing, or p[j] and possibly more
          res = next[j] || (j < m && cur[j + 1]);
        else if (j == m)
          res = false;
        else if (pstar) // "*" matching nothing, or a first character that r[i] must cover whatever it is
          res = r[i].kind == PPAT_ANY && cur[j + 1] && next[j];
        else
          res = ppat_char_covers (&r[i], &p[j]) && next[j + 1];
      }
      cur[j] = res;
    }
    bool *tmp = next; next = cur; cur = tmp;
  }
  const bool result = next[0];
  ddsrt_free (cur);
  ddsrt_free (next);
  ddsrt_free (p);
  ddsrt_free (r);
  return result;
}

bool ac_partition_pattern_intersects (const char *rule_pat, const char *partition)
{
  return ppat_eval (rule_pat, partition, PPAT_INTERSECTS);
}

// The tokens of all rule patterns together as a non-deterministic automaton, simulated
// using bitsets. Each pattern has one position per token and one for its end. Being at a
// position means the characters so far matched all of the pattern before it.
struct ppat_nfa {
  size_t nwords;        // size of a bitset
  uint32_t *star;       // positions of "*"
  uint32_t *accept;     // positions at the end of a pattern
  uint32_t *accept_all; // positions of a "*" at the end of a pattern
  uint32_t *match;      // match[c * nwords]: positions of the other tokens matching c
  unsigned char repr[256]; // representative of the characters no token distinguishes from c
};

// List of distinct position sets, "budget" limits the amount of work
struct ppat_sets {
  size_t nwords, n, max;
  uint32_t *sets;
  size_t budget;
};

// The number of position sets can be exponential in the length of the rule patterns,
// so limit the number of words processed (this takes a few milliseconds at most)
#define PPAT_BUDGET ((size_t) 1 << 22)

enum ppat_add_result { PPAT_ADD_OK, PPAT_ADD_NOT_COVERED, PPAT_ADD_LIMIT };

static void ppat_bit_set (uint32_t *set, size_t i)
{
  set[i / 32] |= (uint32_t) 1 << (i % 32);
}

static bool ppat_sets_intersect (const uint32_t *a, const uint32_t *b, size_t nwords)
{
  for (size_t i = 0; i < nwords; i++)
    if (a[i] & b[i])
      return true;
  return false;
}

static void ppat_nfa_init (struct ppat_nfa *nfa, uint32_t **start, size_t nrules, const char * const *rule_pats)
{
  size_t npos = 0;
  for (size_t k = 0; k < nrules; k++)
    npos += strlen (rule_pats[k]) + 1;
  const size_t nwords = nfa->nwords = (npos + 31) / 32;
  nfa->star = ddsrt_calloc (nwords, sizeof (uint32_t));
  nfa->accept = ddsrt_calloc (nwords, sizeof (uint32_t));
  nfa->accept_all = ddsrt_calloc (nwords, sizeof (uint32_t));
  nfa->match = ddsrt_calloc (256 * nwords, sizeof (uint32_t));
  *start = ddsrt_calloc (nwords, sizeof (uint32_t));
  for (int c = 0; c < 256; c++)
    nfa->repr[c] = 1;

  size_t pos = 0;
  for (size_t k = 0; k < nrules; k++)
  {
    size_t n;
    struct ppat_token *r = ppat_tokenize (rule_pats[k], true, &n);
    ppat_bit_set (*start, pos);
    for (size_t i = 0; i < n; i++, pos++)
    {
      if (r[i].kind == PPAT_STAR)
      {
        ppat_bit_set (nfa->star, pos);
        if (i + 1 == n)
          ppat_bit_set (nfa->accept_all, pos);
        continue;
      }
      // Split the sets of equivalent characters in those that do and those that don't
      // match, using the lowest character in a set as its representative
      unsigned char split[2][256] = { { 0 } };
      for (int c = 1; c < 256; c++)
      {
        const struct ppat_token lit = { .kind = PPAT_LIT, .c = (char) c };
        const bool m = ppat_char_covers (&r[i], &lit);
        if (m)
          ppat_bit_set (nfa->match + (size_t) c * nwords, pos);
        if (split[m][nfa->repr[c]] == 0)
          split[m][nfa->repr[c]] = (unsigned char) c;
        nfa->repr[c] = split[m][nfa->repr[c]];
      }
    }
    ppat_bit_set (nfa->accept, pos++);
    ddsrt_free (r);
  }
  assert (pos <= npos);
}

static void ppat_nfa_fini (struct ppat_nfa *nfa)
{
  ddsrt_free (nfa->star);
  ddsrt_free (nfa->accept);
  ddsrt_free (nfa->accept_all);
  ddsrt_free (nfa->match);
}

// Adds the positions reachable from those in "from" by consuming character c, or by
// consuming nothing if c = 0. The set is not added if it matches whatever follows.
static enum ppat_add_result ppat_sets_add (struct ppat_sets *s, const struct ppat_nfa *nfa, const uint32_t *from, unsigned char c)
{
  const size_t nwords = s->nwords;
  if (s->budget < nwords)
    return PPAT_ADD_LIMIT;
  s->budget -= nwords;

  if (s->n == s->max)
  {
    // "from" may not point into s->sets because of this
    s->max = (s->max == 0) ? 16 : 2 * s->max;
    s->sets = ddsrt_realloc (s->sets, s->max * nwords * sizeof (*s->sets));
  }
  uint32_t * const to = s->sets + s->n * nwords;
  const uint32_t *match = nfa->match + (size_t) c * nwords;
  uint32_t carry_match = 0, carry_star = 0, any = 0;
  for (size_t i = 0; i < nwords; i++)
  {
    // Consuming a character advances past a matching token and stays at a "*"
    const uint32_t adv = from[i] & match[i];
    uint32_t x = (c == 0) ? from[i] : ((adv << 1) | carry_match | (from[i] & nfa->star[i]));
    carry_match = adv >> 31;
    // A "*" also matches nothing, it is never followed by another one
    const uint32_t star = x & nfa->star[i];
    x |= (star << 1) | carry_star;
    carry_star = star >> 31;
    to[i] = x;
    any |= x;
  }
  if (any == 0)
    return PPAT_ADD_NOT_COVERED;
  if (ppat_sets_intersect (to, nfa->accept_all, nwords))
    return PPAT_ADD_OK;
  for (size_t k = 0; k < s->n; k++)
  {
    if (s->budget < nwords)
      return PPAT_ADD_LIMIT;
    s->budget -= nwords;
    if (memcmp (s->sets + k * nwords, to, nwords * sizeof (*to)) == 0)
      return PPAT_ADD_OK;
  }
  s->n++;
  return PPAT_ADD_OK;
}

// Whether all strings matching the partition match at least one of the rule patterns:
// follows all strings matching the partition through the automaton for the rule patterns,
// one partition token at a time, until there is one that none of the patterns match. Errs
// on the side of "false" if that is too much work.
static bool ppat_union_contains (size_t nrules, const char * const *rule_pats, const char *partition)
{
  struct ppat_nfa nfa;
  uint32_t *from;
  size_t m;
  struct ppat_token *p = ppat_tokenize (partition, false, &m);
  ppat_nfa_init (&nfa, &from, nrules, rule_pats);
  const size_t nwords = nfa.nwords;
  struct ppat_sets cur = { .nwords = nwords, .budget = PPAT_BUDGET }, next = { .nwords = nwords };
  enum ppat_add_result res = ppat_sets_add (&cur, &nfa, from, 0);
  for (size_t j = 0; j < m && cur.n > 0 && res == PPAT_ADD_OK; j++)
  {
    // "*" repeatedly consumes any character, adding to the current list; the others
    // consume one character
    const bool star = (p[j].kind == PPAT_STAR);
    struct ppat_sets * const dst = star ? &cur : &next;
    if (!star)
    {
      next.n = 0;
      next.budget = cur.budget;
    }
    for (size_t k = 0; k < cur.n && res == PPAT_ADD_OK; k++)
    {
      memcpy (from, cur.sets + k * nwords, nwords * sizeof (*from));
      if (p[j].kind == PPAT_LIT)
        res = ppat_sets_add (dst, &nfa, from, (unsigned char) p[j].c);
      else
      {
        for (int c = 1; c < 256 && res == PPAT_ADD_OK; c++)
          if (nfa.repr[c] == c)
            res = ppat_sets_add (dst, &nfa, from, (unsigned char) c);
      }
    }
    if (!star)
    {
      const struct ppat_sets tmp = cur; cur = next; next = tmp;
    }
  }
  bool result = (res == PPAT_ADD_OK);
  for (size_t k = 0; k < cur.n && result; k++)
    result = ppat_sets_intersect (cur.sets + k * nwords, nfa.accept, nwords);
  ddsrt_free (cur.sets);
  ddsrt_free (next.sets);
  ddsrt_free (from);
  ddsrt_free (p);
  ppat_nfa_fini (&nfa);
  return result;
}

bool ac_partition_patterns_contain (size_t nrules, const char * const *rule_pats, const char *partition)
{
  // Usually a single pattern covers the partition
  for (size_t k = 0; k < nrules; k++)
    if (ppat_eval (rule_pats[k], partition, PPAT_CONTAINS))
      return true;
  // Without wildcards there is only one name, else the patterns may cover it together
  if (nrules == 0 || strpbrk (partition, "*?") == NULL)
    return false;
  return ppat_union_contains (nrules, rule_pats, partition);
}

