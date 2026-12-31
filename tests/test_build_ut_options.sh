#!/bin/bash
# -----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# -----------------------------------------------------------------------------------------------------------

set -e
source "$(dirname "${BASH_SOURCE[0]}")/build_ut.sh"

checkopts --target first second --target third
[[ ${#TARGETS[@]} -eq 3 && ${TARGETS[0]} == first && ${TARGETS[1]} == second && ${TARGETS[2]} == third ]]

for option in -u --ut; do
  checkopts "$option" acl
  [[ "$ENABLE_UT" == on && "$UT_TARGET" == acl ]]
done

checkopts --ut=acl
[[ "$ENABLE_UT" == on && "$UT_TARGET" == acl ]]
checkopts -u -t first
[[ "$ENABLE_UT" == on && "$UT_TARGET" == full && ${#TARGETS[@]} -eq 1 && ${TARGETS[0]} == first ]]

if (checkopts --target first -j2 third); then
  echo "Expected a target after -j2 to require another --target" >&2
  exit 1
fi
