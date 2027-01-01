// Copyright(c) 2006 to 2019 ZettaScale Technology and others
//
// This program and the accompanying materials are made available under the
// terms of the Eclipse Public License v. 2.0 which is available at
// http://www.eclipse.org/legal/epl-2.0, or the Eclipse Distribution License
// v. 1.0 which is available at
// http://www.eclipse.org/org/documents/edl-v10.php.
//
// SPDX-License-Identifier: EPL-2.0 OR BSD-3-Clause

#include <stdio.h>
#include <string.h>
#include "CUnit/CUnit.h"
#include "CUnit/Test.h"
#include "assert.h"
#include "dds/ddsrt/heap.h"
#include "access_control_utils.h"


CU_Test(ddssec_builtin_access_control_fnmatch, basic)
{
  CU_ASSERT_NEQ (ac_fnmatch("", ""), 0);
  CU_ASSERT_NEQ (ac_fnmatch("abc", "abc"), 0);
  CU_ASSERT (!ac_fnmatch("abc", "ab"));
  CU_ASSERT (!ac_fnmatch("", "a"));
  CU_ASSERT (!ac_fnmatch("a", ""));

  CU_ASSERT_NEQ (ac_fnmatch("a?", "ab"), 0);
  CU_ASSERT_NEQ (ac_fnmatch("?b", "ab"), 0);
  CU_ASSERT_NEQ (ac_fnmatch("a?c", "abc"), 0);
  CU_ASSERT (!ac_fnmatch("a?", "abc"));
  CU_ASSERT (!ac_fnmatch("?c", "abc"));

  CU_ASSERT_NEQ (ac_fnmatch("a*", "a"), 0);
  CU_ASSERT_NEQ (ac_fnmatch("a*", "abc"), 0);
  CU_ASSERT_NEQ (ac_fnmatch("a*c", "abc"), 0);
  CU_ASSERT_NEQ (ac_fnmatch("a*c", "abbc"), 0);
  CU_ASSERT_NEQ (ac_fnmatch("*c", "abc"), 0);
  CU_ASSERT_NEQ (ac_fnmatch("*c", "c"), 0);
  CU_ASSERT (!ac_fnmatch("a*", ""));
  CU_ASSERT (!ac_fnmatch("a*c", "bc"));

  CU_ASSERT_NEQ (ac_fnmatch("[ab]", "a"), 0);
  CU_ASSERT_NEQ (ac_fnmatch("[ab]", "b"), 0);
  CU_ASSERT_NEQ (ac_fnmatch("a[bc]", "ab"), 0);
  CU_ASSERT_NEQ (ac_fnmatch("a[bc]", "ac"), 0);
  CU_ASSERT_NEQ (ac_fnmatch("a[bc]d", "abd"), 0);
  CU_ASSERT_NEQ (ac_fnmatch("a[b-d]", "ab"), 0);
  CU_ASSERT_NEQ (ac_fnmatch("a[b-d]", "ac"), 0);
  CU_ASSERT_NEQ (ac_fnmatch("a[b-d]", "ad"), 0);
  CU_ASSERT_NEQ (ac_fnmatch("a[-b]", "ab"), 0);
  CU_ASSERT (ac_fnmatch("a[!b]", "ac"));
  CU_ASSERT (ac_fnmatch("a[!bc]d", "aad"));
  CU_ASSERT_NEQ (ac_fnmatch("a]", "a]"), 0);
  CU_ASSERT (!ac_fnmatch("[ab]", "c"));
  CU_ASSERT (!ac_fnmatch("a[bc]", "ad"));
  CU_ASSERT (!ac_fnmatch("a[bc]", "abc"));
  CU_ASSERT (!ac_fnmatch("a[b-]", "ab"));
  CU_ASSERT (!ac_fnmatch("a[-", "a"));
  CU_ASSERT (!ac_fnmatch("a[", "a["));
  CU_ASSERT (!ac_fnmatch("a[-", "a[-"));
  CU_ASSERT (!ac_fnmatch("a[!b]", "ab"));
  CU_ASSERT (!ac_fnmatch("a[!bc]d", "abd"));
  CU_ASSERT (!ac_fnmatch("a[!b-d]", "ac"));
  CU_ASSERT (!ac_fnmatch("a[!-b]", "ab"));
}

CU_Test(ddssec_builtin_access_control_subject_name, equal)
{
  const char *grant = "CN=safety_admin,OU=control,O=AcmeCorp,C=US";
  CU_ASSERT (ac_check_subjects_are_equal (grant, "CN=safety_admin,OU=control,O=AcmeCorp,C=US"));
  // different order and whitespace around the separators
  CU_ASSERT (ac_check_subjects_are_equal (grant, "C=US,O=AcmeCorp,OU=control,CN=safety_admin"));
  CU_ASSERT (ac_check_subjects_are_equal (grant, "C = US, O = AcmeCorp, OU = control, CN = safety_admin"));
  CU_ASSERT (ac_check_subjects_are_equal ("CN=a,OU=x,OU=y", "OU=y,CN=a,OU=x"));
}

CU_Test(ddssec_builtin_access_control_subject_name, not_equal)
{
  const char *grant = "CN=safety_admin,OU=control,O=AcmeCorp,C=US";
  CU_ASSERT (!ac_check_subjects_are_equal (grant, "CN=safety_admin,OU=control,O=AcmeCorp,C=NL"));
  CU_ASSERT (!ac_check_subjects_are_equal (grant, "CN=other,OU=control,O=AcmeCorp,C=US"));
  // the identity's subject name has an attribute the grant doesn't have
  CU_ASSERT (!ac_check_subjects_are_equal (grant, "CN=safety_admin,OU=control,O=AcmeCorp,C=US,L=Here"));
  // in the identity's subject name, "/" and "|" are part of the value, and empty
  // attributes are invalid
  CU_ASSERT (!ac_check_subjects_are_equal ("CN=test,O=Example", "CN=test/,O=Example"));
  CU_ASSERT (!ac_check_subjects_are_equal ("CN=test,O=Example", "CN=test|,O=Example"));
  CU_ASSERT (!ac_check_subjects_are_equal ("CN=test,O=Example", "CN=test,,O=Example"));
  CU_ASSERT (!ac_check_subjects_are_equal ("CN=test,O=Example", "CN=test,O=Example,"));
  // an escaped comma doesn't separate attributes
  CU_ASSERT (!ac_check_subjects_are_equal ("CN=test,O=Example", "CN=test\\,O=Example"));
}

CU_Test(ddssec_builtin_access_control_subject_name, subset)
{
  // the identity's subject name has a subset of the attributes of the grant
  const char *grant = "CN=safety_admin,OU=control,O=AcmeCorp,C=US";
  CU_ASSERT (!ac_check_subjects_are_equal (grant, "O=AcmeCorp,C=US"));
  CU_ASSERT (!ac_check_subjects_are_equal (grant, "CN=safety_admin,O=AcmeCorp,C=US"));
  CU_ASSERT (!ac_check_subjects_are_equal (grant, "O=AcmeCorp,O=AcmeCorp,C=US,C=US"));
  CU_ASSERT (!ac_check_subjects_are_equal (grant, ""));
  CU_ASSERT (!ac_check_subjects_are_equal ("CN=a,OU=x,OU=y", "CN=a,OU=x,OU=x"));
  CU_ASSERT (!ac_check_subjects_are_equal ("CN=a,OU=x,OU=x", "CN=a,OU=x,OU=y"));
}

static bool pattern_contains (const char *rule, const char *partition)
{
  return ac_partition_patterns_contain (1, &rule, partition);
}

CU_Test(ddssec_builtin_access_control_partition, without_wildcards)
{
  // without wildcards in the partition, both are the same as ac_fnmatch
  const char *rules[] = { "", "x", "xy", "x?", "?", "*", "x*", "*y", "[a-x]y", "[!x]y", "[x", "x[]y" };
  const char *parts[] = { "", "x", "xy", "yy", "xyz", "[x", "x[]y", "x]y" };
  for (size_t i = 0; i < sizeof (rules) / sizeof (rules[0]); i++)
  {
    for (size_t j = 0; j < sizeof (parts) / sizeof (parts[0]); j++)
    {
      const bool exp = ac_fnmatch (rules[i], parts[j]);
      CU_ASSERT_EQ (ac_partition_pattern_intersects (rules[i], parts[j]), exp);
      CU_ASSERT_EQ (pattern_contains (rules[i], parts[j]), exp);
    }
  }
}

CU_Test(ddssec_builtin_access_control_partition, intersects)
{
  CU_ASSERT (ac_partition_pattern_intersects ("safety_override", "safety_*"));
  CU_ASSERT (ac_partition_pattern_intersects ("safety_override", "*"));
  CU_ASSERT (ac_partition_pattern_intersects ("safety_override", "*_over*"));
  CU_ASSERT (ac_partition_pattern_intersects ("safety_override", "safety_overrid?"));
  CU_ASSERT (ac_partition_pattern_intersects ("x?", "*y"));
  CU_ASSERT (ac_partition_pattern_intersects ("x*", "*y"));
  CU_ASSERT (ac_partition_pattern_intersects ("[a-c]x", "?x"));
  CU_ASSERT (ac_partition_pattern_intersects ("[a-c]x", "*"));
  CU_ASSERT (ac_partition_pattern_intersects ("", "*"));
  CU_ASSERT (!ac_partition_pattern_intersects ("safety_override", "robot_*"));
  CU_ASSERT (!ac_partition_pattern_intersects ("safety_override", "safety_?"));
  CU_ASSERT (!ac_partition_pattern_intersects ("x?", "?"));
  CU_ASSERT (!ac_partition_pattern_intersects ("[a-c]x", "d*"));
  CU_ASSERT (!ac_partition_pattern_intersects ("", "?*"));
  CU_ASSERT (!ac_partition_pattern_intersects ("[x", "*"));
}

CU_Test(ddssec_builtin_access_control_partition, contains)
{
  CU_ASSERT (pattern_contains ("*", "safety_*"));
  CU_ASSERT (pattern_contains ("safety_*", "safety_*"));
  CU_ASSERT (pattern_contains ("safety_*", "safety_o*"));
  CU_ASSERT (pattern_contains ("safety_*", "safety_?"));
  CU_ASSERT (pattern_contains ("robot_?", "robot_?"));
  CU_ASSERT (pattern_contains ("??", "??"));
  CU_ASSERT (pattern_contains ("x?*", "x*?"));
  CU_ASSERT (pattern_contains ("*x*", "*x*"));
  // the "?" can match a character of the "*" in the partition or the "x"
  CU_ASSERT (pattern_contains ("?*", "*x"));
  CU_ASSERT (pattern_contains ("*?", "x*"));
  CU_ASSERT (!pattern_contains ("??*", "*x"));
  CU_ASSERT (!pattern_contains ("?*", "*"));
  CU_ASSERT (!pattern_contains ("robot_?", "robot_*"));
  CU_ASSERT (!pattern_contains ("?", "*"));
  CU_ASSERT (!pattern_contains ("safety_o*", "safety_*"));
  CU_ASSERT (!pattern_contains ("x", "?"));
  CU_ASSERT (!pattern_contains ("[a-z]", "?"));
  CU_ASSERT (!pattern_contains ("", "*"));
}

static void partition_pattern_name (char *buf, unsigned k, unsigned len)
{
  for (unsigned i = 0; i < len; i++, k /= 4)
    buf[i] = "ab?*"[k % 4];
  buf[len] = 0;
}

CU_Test(ddssec_builtin_access_control_partition, exhaustive)
{
  // compare with the partition names of up to 6 characters from "abc" matching the
  // patterns of up to 3 characters from "ab?*"
  enum { NSTR = 1 + 3 + 9 + 27 + 81 + 243 + 729 };
  static char strs[NSTR][7];
  unsigned nstr = 0;
  for (unsigned len = 0; len <= 6; len++)
  {
    unsigned count = 1;
    for (unsigned i = 0; i < len; i++)
      count *= 3;
    for (unsigned k = 0; k < count; k++, nstr++)
    {
      unsigned x = k;
      for (unsigned i = 0; i < len; i++, x /= 3)
        strs[nstr][i] = "abc"[x % 3];
      strs[nstr][len] = 0;
    }
  }
  CU_ASSERT_EQ_FATAL (nstr, NSTR);

  char rule[4], part[4];
  for (unsigned rlen = 0, rcount = 1; rlen <= 3; rlen++, rcount *= 4)
  {
    for (unsigned rk = 0; rk < rcount; rk++)
    {
      partition_pattern_name (rule, rk, rlen);
      for (unsigned plen = 0, pcount = 1; plen <= 3; plen++, pcount *= 4)
      {
        for (unsigned pk = 0; pk < pcount; pk++)
        {
          partition_pattern_name (part, pk, plen);
          bool intersects = false, contains = true;
          for (unsigned i = 0; i < NSTR; i++)
          {
            if (ac_fnmatch (part, strs[i]))
            {
              const bool m = ac_fnmatch (rule, strs[i]);
              intersects = intersects || m;
              contains = contains && m;
            }
          }
          if (ac_partition_pattern_intersects (rule, part) != intersects || pattern_contains (rule, part) != contains)
          {
            printf ("rule \"%s\" partition \"%s\": expected intersects %d contains %d\n", rule, part, intersects, contains);
            CU_FAIL ("partition pattern");
          }
        }
      }
    }
  }
}

CU_Test(ddssec_builtin_access_control_partition, contains_combined)
{
#define PS(...) (const char *[]){__VA_ARGS__,0}
  const struct {
    const char **rules;
    const char *partition;
    bool contains;
  } tests[] = {
    { PS("?", "??*"), "?*", true },
    { PS("??*", "?"), "?*", true },
    { PS("?", "??*"), "*", false }, // not the empty string
    { PS("", "?", "??*"), "*", true },
    { PS("?", "???*"), "?*", false }, // not those of 2 characters
    { PS("[a]*", "[!a]*"), "?*", true },
    { PS("[a]*", "[!a]*"), "*", false },
    { PS("[a]*", "[!ab]*"), "?*", false },
    { PS("[a-m]x", "[!a-m]x"), "?x", true },
    { PS("[a-m]x", "[!a-m]y"), "?x", false },
    { PS("x", "x?*"), "x*", true },
    { PS("x", "x?*"), "x*y", true },
    { PS("x", "x?"), "x*", false },
    { PS("*[a]", "*[!a]", ""), "*", true },
    { PS("*[a]", "*[!a]"), "*", false },
    { PS("[\x01-\x7f]", "[\x80-\xff]"), "?", true },
    { PS("[\x01-\x7f]", "[\x81-\xff]"), "?", false },
    { PS("robot_1", "robot_2"), "robot_?", false },
    { PS("[x", "?"), "?*", false } // invalid class matches nothing
  };
#undef PS
  for (size_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    size_t n = 0;
    while (tests[i].rules[n])
      n++;
    CU_ASSERT_EQ (ac_partition_patterns_contain (n, tests[i].rules, tests[i].partition), tests[i].contains);
  }
  CU_ASSERT (!ac_partition_patterns_contain (0, NULL, "*"));
  CU_ASSERT (!ac_partition_patterns_contain (0, NULL, ""));
}

CU_Test(ddssec_builtin_access_control_partition, contains_combined_exhaustive)
{
  // compare with the partition names of up to 5 characters from "abc]" for all pairs of
  // rule patterns and all partitions of up to 2 tokens ("]" because ac_fnmatch treats it
  // differently from other characters in a character class)
  static const char *toks[] = { "", "a", "b", "?", "*", "[ab]", "[!a]" };
  enum { NTOK = sizeof (toks) / sizeof (toks[0]), NPAT = NTOK * NTOK };
  enum { NSTR = 1 + 4 + 16 + 64 + 256 + 1024 };
  static char strs[NSTR][6], pats[NPAT][9];
  static bool match[NPAT][NSTR];
  unsigned nstr = 1;
  for (unsigned i = 0; nstr < NSTR; i++)
  {
    const size_t len = strlen (strs[i]);
    for (unsigned c = 0; c < 4; c++, nstr++)
    {
      // strs is zero-initialized, so the result is always terminated
      memcpy (strs[nstr], strs[i], len);
      strs[nstr][len] = "abc]"[c];
    }
  }
  for (unsigned i = 0; i < NPAT; i++)
  {
    (void) snprintf (pats[i], sizeof (pats[i]), "%s%s", toks[i / NTOK], toks[i % NTOK]);
    for (unsigned k = 0; k < NSTR; k++)
      match[i][k] = ac_fnmatch (pats[i], strs[k]);
  }
  unsigned nfailed = 0;
  for (unsigned part = 0; part < NPAT; part++)
  {
    if (strchr (pats[part], '['))
      continue;
    for (unsigned r1 = 0; r1 < NPAT; r1++)
    {
      for (unsigned r2 = 0; r2 < NPAT; r2++)
      {
        bool contains = true;
        for (unsigned k = 0; k < NSTR && contains; k++)
          contains = !match[part][k] || match[r1][k] || match[r2][k];
        const char *rules[] = { pats[r1], pats[r2] };
        if (ac_partition_patterns_contain (2, rules, pats[part]) != contains)
        {
          printf ("rules \"%s\" \"%s\" partition \"%s\": expected contains %d\n", rules[0], rules[1], pats[part], contains);
          nfailed++;
        }
      }
    }
  }
  CU_ASSERT_EQ (nfailed, 0);
}

CU_Test(ddssec_builtin_access_control_partition, contains_combined_limit)
{
  // The two rules together cover all names of more than n characters, but there are
  // 2^n combinations to consider: for a large n it must give up and return false
  for (int n = 5; n <= 30; n += 25)
  {
    char q[31], r1[40], r2[40], part[40];
    memset (q, '?', (size_t) n);
    q[n] = 0;
    (void) snprintf (r1, sizeof (r1), "*[a]%s", q);
    (void) snprintf (r2, sizeof (r2), "*[!a]%s", q);
    (void) snprintf (part, sizeof (part), "?%s*", q);
    const char *rules[] = { r1, r2, part };
    CU_ASSERT_EQ (ac_partition_patterns_contain (2, rules, part), n == 5);
    // a single pattern covering it doesn't suffer from this
    CU_ASSERT (ac_partition_patterns_contain (3, rules, part));
  }
}

CU_Test(ddssec_builtin_access_control_partition, long_partition)
{
  // a long partition name must not cause deep recursion
  const size_t len = 100000;
  char *part = ddsrt_malloc (len + 1);
  for (size_t i = 0; i < len; i++)
    part[i] = (i % 2) ? '*' : 'x';
  part[len] = 0;
  CU_ASSERT (ac_partition_pattern_intersects ("*x*", part));
  CU_ASSERT (!pattern_contains ("x*x", part));
  CU_ASSERT (pattern_contains ("x*", part));
  const char *rules[] = { "x", "x?*" };
  CU_ASSERT (ac_partition_patterns_contain (2, rules, part));
  ddsrt_free (part);
}
