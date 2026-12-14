#!/bin/sh
# Replace one live function. The hook warns and holds exec, then a new page
# is checked and swapped. The old page is not patched.
cd "$(dirname "$0")/.." || exit 1

./tpcc --jit tests/jitround.tpth_s >/tmp/tpcc_jitround.out || {
  echo "replace did not run"
  cat /tmp/tpcc_jitround.out
  exit 1
}
grep -q 'jit hot .*dirty=yes jit-fn=yes check=same hook=replace warn=1' /tmp/tpcc_jitround.out || {
  echo "hook did not warn before the swap"
  cat /tmp/tpcc_jitround.out
  exit 1
}
grep -qx 'result 0' /tmp/tpcc_jitround.out || {
  echo "hot did not return the new body"
  cat /tmp/tpcc_jitround.out
  exit 1
}
if ./tpcc --jit tests/jitreplbad.tpth_s >/tmp/tpcc_jitreplbad.err 2>&1; then
  echo "a different shape was accepted"
  exit 1
fi
grep -q 'replace wants the same shape' /tmp/tpcc_jitreplbad.err || {
  echo "shape check failed for a different reason"
  cat /tmp/tpcc_jitreplbad.err
  exit 1
}
echo "replace: held, warned, swapped"
