#!/bin/bash
# usage: wait-run.sh RUN_ID : ends when the run ends, or names the first job that failed (docs/RELEASE-STEPS.md).
R=$1; while :; do o=$(gh api "repos/4pdara/androdos/actions/runs/$R/jobs?per_page=100" --jq '.jobs[]|select(.conclusion=="failure")|"FAILED \(.id) \(.name): \([.steps[]|select(.conclusion=="failure")|.name]|join(","))"' 2>/dev/null); s=$(gh api repos/4pdara/androdos/actions/runs/$R --jq '"\(.status) \(.conclusion)"' 2>/dev/null); [ -n "$o" ] && echo "$o" && break; case "$s" in completed*) echo "$s"; break;; esac; sleep 60; done
