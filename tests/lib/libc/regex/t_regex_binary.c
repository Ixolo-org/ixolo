/*	$NetBSD: t_regex_binary.c,v 1.1 2025/01/01 18:13:48 christos Exp $	*/

/*-
 * Copyright (c) 2024 The NetBSD Foundation, Inc.
 * All rights reserved.
 *
 * This code is derived from software contributed to The NetBSD Foundation
 * by Christos Zoulas.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE NETBSD FOUNDATION, INC. AND CONTRIBUTORS
 * ``AS IS'' AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED
 * TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL THE FOUNDATION OR CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 */

#include <sys/cdefs.h>
__RCSID("$NetBSD: t_regex_binary.c,v 1.1 2025/01/01 18:13:48 christos Exp $");

#include <atf-c.h>
#include <regex.h>
#include <stdlib.h>
#include <string.h>

ATF_TC(negative_ranges);
ATF_TC_HEAD(negative_ranges, tc)
{
	atf_tc_set_md_var(tc, "descr", "Test negative ranges compilation");
}
ATF_TC_BODY(negative_ranges, tc)
{
	regex_t re;
	char msg[1024];
	int e;

	if ((e = regcomp(&re, "[\xe0-\xf1][\xa0-\xd1].*", REG_EXTENDED)) != 0) {
		regerror(e, &re, msg, sizeof(msg));
		ATF_REQUIRE_MSG(0, "regcomp failed %s", msg);
	}
	regfree(&re);
}

ATF_TC(negative_char);
ATF_TC_HEAD(negative_char, tc)
{
	atf_tc_set_md_var(tc, "descr",
	    "Test negative char in braces compilation");
}
ATF_TC_BODY(negative_char, tc)
{
	regex_t re;
	char msg[1024];
	int e;

	/* PR/58910 */
	if ((e = regcomp(&re, ": j:[]j:[]j:[\xd9j:[]", REG_EXTENDED)) != 0) {
		regerror(e, &re, msg, sizeof(msg));
		ATF_REQUIRE_MSG(0, "regcomp failed %s", msg);
	}
	regfree(&re);
}

ATF_TC(coll_elem_high_byte);
ATF_TC_HEAD(coll_elem_high_byte, tc)
{
	atf_tc_set_md_var(tc, "descr",
	    "Test !NLS collating element with high byte");
}
ATF_TC_BODY(coll_elem_high_byte, tc)
{
	regex_t re;
	char msg[1024];
	int e;

	if ((e = regcomp(&re, "[[.\xd9.]]", 0)) != 0) {
		regerror(e, &re, msg, sizeof(msg));
		ATF_REQUIRE_MSG(0, "regcomp failed %s", msg);
	}
	ATF_REQUIRE_EQ(regexec(&re, "\xd9", 0, NULL, 0), 0);
	regfree(&re);

	if ((e = regcomp(&re, "[[.\xd9.]]", REG_ICASE)) != 0) {
		regerror(e, &re, msg, sizeof(msg));
		ATF_REQUIRE_MSG(0, "regcomp REG_ICASE failed %s", msg);
	}
	ATF_REQUIRE_EQ(regexec(&re, "\xd9", 0, NULL, 0), 0);
	regfree(&re);
}

ATF_TC(ordinary_high_byte_icase);
ATF_TC_HEAD(ordinary_high_byte_icase, tc)
{
	atf_tc_set_md_var(tc, "descr",
	    "Test !NLS ordinary high byte with REG_ICASE");
}
ATF_TC_BODY(ordinary_high_byte_icase, tc)
{
	regex_t re;
	char msg[1024];
	int e;

	if ((e = regcomp(&re, "\xd9", REG_EXTENDED | REG_ICASE)) != 0) {
		regerror(e, &re, msg, sizeof(msg));
		ATF_REQUIRE_MSG(0, "regcomp failed %s", msg);
	}
	ATF_REQUIRE_EQ(regexec(&re, "\xd9", 0, NULL, 0), 0);
	regfree(&re);
}

ATF_TC(regsub_bounds);
ATF_TC_HEAD(regsub_bounds, tc)
{
	atf_tc_set_md_var(tc, "descr",
	    "Test regnsub/regasub bounds, zero length, exact fit, and bad rm");
}
ATF_TC_BODY(regsub_bounds, tc)
{
	regmatch_t rm[2];
	char area[32];
	char *out;
	char s63[64], s64[65];
	ssize_t n;

	rm[0].rm_so = 0;
	rm[0].rm_eo = 10;
	rm[1].rm_so = 5;
	rm[1].rm_eo = 2; /* inverted: must be ignored */

	/* Truncation past len + 1 must not write past buffer end */
	memset(area, 0x5a, sizeof(area));
	n = regnsub(area + 8, 4, "abcdefghij", rm, "0123456789");
	ATF_REQUIRE_EQ(n, 10);
	ATF_CHECK_STREQ(area + 8, "abc");
	for (size_t i = 0; i < 8; i++)
		ATF_REQUIRE_EQ((unsigned char)area[i], 0x5a);
	for (size_t i = 12; i < sizeof(area); i++)
		ATF_REQUIRE_EQ((unsigned char)area[i], 0x5a);

	/* len == 0 must not write buf[-1] */
	memset(area, 0x5a, sizeof(area));
	n = regnsub(area + 8, 0, "hello", rm, "");
	ATF_REQUIRE_EQ(n, 5);
	for (size_t i = 0; i < sizeof(area); i++)
		ATF_REQUIRE_EQ((unsigned char)area[i], 0x5a);

	/* NULL, 0 queries length without allocating or crashing */
	n = regnsub(NULL, 0, "hello", rm, "");
	ATF_REQUIRE_EQ(n, 5);

	/* Inverted rm_eo < rm_so must be safely skipped */
	n = regnsub(area, 8, "a\\1b", rm, "0123456789");
	ATF_REQUIRE_EQ(n, 2);
	ATF_CHECK_STREQ(area, "ab");

	/* regasub exact 63-byte and 64-byte outputs (REINCR boundary) */
	memset(s63, 'A', 63);
	s63[63] = '\0';
	out = NULL;
	n = regasub(&out, s63, rm, "");
	ATF_REQUIRE_EQ(n, 63);
	ATF_REQUIRE(out != NULL);
	ATF_CHECK_STREQ(out, s63);
	free(out);

	memset(s64, 'B', 64);
	s64[64] = '\0';
	out = NULL;
	n = regasub(&out, s64, rm, "");
	ATF_REQUIRE_EQ(n, 64);
	ATF_REQUIRE(out != NULL);
	ATF_CHECK_STREQ(out, s64);
	free(out);
}

ATF_TP_ADD_TCS(tp)
{

	ATF_TP_ADD_TC(tp, negative_ranges);
	ATF_TP_ADD_TC(tp, negative_char);
	ATF_TP_ADD_TC(tp, coll_elem_high_byte);
	ATF_TP_ADD_TC(tp, ordinary_high_byte_icase);
	ATF_TP_ADD_TC(tp, regsub_bounds);
	return atf_no_error();
}
