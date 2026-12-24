#!/bin/bash
# The NSEC record P4OS adds to its mDNS answers (aos_mdns_nsec.h), built and run on the Mac.
set -e
cd "$(dirname "$0")/../.."
o=$(mktemp -d); trap 'rm -rf "$o"' EXIT
cc -std=c11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -Icomponents/aos_hal tests/mdns_host/test_nsec.c -o "$o/t"
"$o/t"
