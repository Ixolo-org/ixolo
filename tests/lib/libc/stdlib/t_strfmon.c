/*-
 * Copyright (c) 2026 The Ixolo Project.
 * All rights reserved.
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
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE AUTHOR OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 */

#include <sys/cdefs.h>

#include <atf-c.h>
#include <errno.h>
#include <locale.h>
#include <math.h>
#include <monetary.h>
#include <string.h>

ATF_TC(strfmon_basic);
ATF_TC_HEAD(strfmon_basic, tc)
{
	atf_tc_set_md_var(tc, "descr",
	    "Test basic strfmon(3) and strfmon_l(3) formatting");
}

ATF_TC_BODY(strfmon_basic, tc)
{
	char buf[64];
	ssize_t n;

	(void)setlocale(LC_ALL, "C");

	n = strfmon(buf, sizeof(buf), "%.2n", 1234.56);
	ATF_REQUIRE(n > 0);
	ATF_CHECK_STREQ(buf, "1234.56");

	n = strfmon_l(buf, sizeof(buf), LC_GLOBAL_LOCALE, "%.2n", 1234.56);
	ATF_REQUIRE(n > 0);
	ATF_CHECK_STREQ(buf, "1234.56");
}

ATF_TC(strfmon_e2big);
ATF_TC_HEAD(strfmon_e2big, tc)
{
	atf_tc_set_md_var(tc, "descr",
	    "Test E2BIG checks for zero buffer and huge precisions");
}

ATF_TC_BODY(strfmon_e2big, tc)
{
	char buf[64];

	(void)setlocale(LC_ALL, "C");

	errno = 0;
	ATF_CHECK_EQ(strfmon(buf, 0, "%.0n", 1.0), -1);
	ATF_CHECK_EQ(errno, E2BIG);

	errno = 0;
	ATF_CHECK_EQ(strfmon(buf, sizeof(buf), "%.999999999999n", 1.0), -1);
	ATF_CHECK_EQ(errno, E2BIG);

	errno = 0;
	ATF_CHECK_EQ(strfmon(buf, sizeof(buf), "%#999999999999n", 1.0), -1);
	ATF_CHECK_EQ(errno, E2BIG);
}

ATF_TC(strfmon_nonfinite);
ATF_TC_HEAD(strfmon_nonfinite, tc)
{
	atf_tc_set_md_var(tc, "descr",
	    "Test strfmon(3) formatting of INFINITY and NAN with right_prec > 2");
}

ATF_TC_BODY(strfmon_nonfinite, tc)
{
	char buf[64];
	ssize_t n;

	(void)setlocale(LC_ALL, "C");

	n = strfmon(buf, sizeof(buf), "%.5n", INFINITY);
	ATF_REQUIRE(n > 0);
	ATF_CHECK(strstr(buf, "inf") != NULL || strstr(buf, "INF") != NULL);

	n = strfmon(buf, sizeof(buf), "%.5n", NAN);
	ATF_REQUIRE(n > 0);
	ATF_CHECK(strstr(buf, "nan") != NULL || strstr(buf, "NAN") != NULL);
}

ATF_TC(strfmon_space_char);
ATF_TC_HEAD(strfmon_space_char, tc)
{
	atf_tc_set_md_var(tc, "descr",
	    "Test that space_char does not leak across format specifiers");
}

ATF_TC_BODY(strfmon_space_char, tc)
{
	char buf[128];
	ssize_t n;

	(void)setlocale(LC_ALL, "C");

	n = strfmon(buf, sizeof(buf), "%i %n", 1.23, 4.56);
	ATF_REQUIRE(n > 0);
	ATF_CHECK_STREQ(buf, "1.23 4.56");
}

ATF_TP_ADD_TCS(tp)
{

	ATF_TP_ADD_TC(tp, strfmon_basic);
	ATF_TP_ADD_TC(tp, strfmon_e2big);
	ATF_TP_ADD_TC(tp, strfmon_nonfinite);
	ATF_TP_ADD_TC(tp, strfmon_space_char);

	return atf_no_error();
}
