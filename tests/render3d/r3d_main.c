/*
 * Test runner entry for Lunivect::Render3D unit tests (T6-R3D-01, RFC-0024).
 * SPDX-License-Identifier: MIT
 */
#include "lnv_test.h"

LNV_DECLARE_SUITE(render3d)

int main(int argc, char **argv)
{
    const LnvTestSuiteRef suites[] = {LNV_SUITE_REF(render3d)};
    return lnv_test_run(suites, sizeof(suites) / sizeof(suites[0]), argc, argv);
}
