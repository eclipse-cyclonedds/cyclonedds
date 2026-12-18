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

#include "CUnit/Test.h"
#include "mcpp_lib.h"

/* A file reached through an include directory that itself includes a file
   from its own directory with "": the line marker for the inner file must
   name the directory the file was found in, or idlc rejects the marker
   because the path does not exist. */
CU_Test(idlpp_include, nested_quoted_include_line_marker)
{
  char incdir[] = IDLPP_TEST_DATA_DIR "/nested-include/inc";
  char input[] = IDLPP_TEST_DATA_DIR "/nested-include/main.idl";
  char *argv[] = { "idlpp", "-I", incdir, input, NULL };
  mcpp_use_mem_buffers(1);
  CU_ASSERT_EQ_FATAL(mcpp_lib_main(4, argv), 0);
  const char *output = mcpp_get_mem_buffer(MCPP_OUT);
  CU_ASSERT_NEQ_FATAL(output, NULL);
  CU_ASSERT_NEQ(strstr(output, "/nested-include/inc/sub/dir/outer.idl\""), NULL);
  CU_ASSERT_NEQ(strstr(output, "/nested-include/inc/sub/dir/inner.idl\""), NULL);
  CU_ASSERT_EQ(strstr(output, "/nested-include/inc/inner.idl\""), NULL);
  CU_ASSERT_NEQ(strstr(output, "struct inner"), NULL);
  mcpp_use_mem_buffers(1); /* Release output and reset the buffers. */
}
