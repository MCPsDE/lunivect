/*
 * Lunivect Scene3D test suite runner (T6-S3D-01, RFC-0024 §3).
 * SPDX-License-Identifier: MIT
 */
#include "lnv_test.h"

LNV_DECLARE_SUITE(scene3d)

int main(int argc, char **argv)
{
    const LnvTestSuiteRef suites[] = {LNV_SUITE_REF(scene3d)};
    return lnv_test_run(suites, sizeof(suites) / sizeof(suites[0]), argc, argv);
}
