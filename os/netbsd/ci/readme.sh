#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
#
# readme.sh HEADING
#
# Do what README.md says below HEADING, word for word.

set -eu
cd "$(dirname "$0")/../../.."
awk -v want="### $1" '/^#/ { on = $0 == want }
    on && /^    / { print substr($0, 5) }' README.md > readme.steps
[ -s readme.steps ]
sh -ex readme.steps
