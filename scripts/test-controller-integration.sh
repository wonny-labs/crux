#!/usr/bin/env bash
# Alias kept until downstream callers switch to scripts/test-integration-probe.sh; then it is deleted.
exec "$(dirname "${BASH_SOURCE[0]}")/test-integration-probe.sh" "$@"
