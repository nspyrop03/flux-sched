#!/bin/bash
#flux: -N2 -n8

flux run -N2 -n4 -c2 hostname
jobid=$(flux job last)

echo "---"
echo "inner jobid: $jobid"
echo "---"

flux job info "$jobid" jobspec | jq

echo "---"
flux jobs -a
