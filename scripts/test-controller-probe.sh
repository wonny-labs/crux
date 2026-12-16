#!/usr/bin/env bash
# Alias of test-integration-probe.sh under the name used downstream.
exec "$(dirname "${BASH_SOURCE[0]}")/test-integration-probe.sh" "$@"
