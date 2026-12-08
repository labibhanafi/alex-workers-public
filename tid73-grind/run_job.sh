#!/bin/bash
# args: c0_hex slot threshold tries_per_stage partition
set -u
C0="$1"; SLOT="$2"; THRESH="$3"; TRIES="$4"; PART="$5"
NONCES=""
C="$C0"
for STAGE in 0 1 2 3; do
  ATTEMPT=0
  while : ; do
    START=$(( (PART * 1000003 + STAGE * 7919 + ATTEMPT * 104729) % 2000000000 ))
    OUT=$(./grind "$C" "$SLOT" "$THRESH" "$START" "$TRIES" 4)
    echo "stage $STAGE attempt $ATTEMPT: $OUT"
    if echo "$OUT" | grep -q "^FOUND"; then
      NONCE=$(echo "$OUT" | awk '{print $2}')
      LEAF=$(echo "$OUT" | awk '{print $3}')
      # verify leaf with python
      python3 - "$C" "$NONCE" "$SLOT" "$THRESH" "$LEAF" <<'PYEOF'
import hashlib, sys
c=bytes.fromhex(sys.argv[1]); nonce=int(sys.argv[2]); slot=int(sys.argv[3]); th=int(sys.argv[4]); leaf=sys.argv[5]
pre=c[:8]+nonce.to_bytes(8,"big")+(16384+slot).to_bytes(4,"big")+bytes([0x82,0x82])+c
d=hashlib.sha256(pre).digest()
assert d.hex()==leaf, "leaf mismatch"
assert int.from_bytes(d[:8],"big")<th, "threshold fail"
print("verified")
PYEOF
      [ $? -ne 0 ] && { echo "VERIFY FAILED"; exit 3; }
      NONCES="$NONCES $NONCE"
      C="$LEAF"
      break
    fi
    ATTEMPT=$((ATTEMPT+1))
    [ $ATTEMPT -ge 6 ] && { echo "STAGE $STAGE EXHAUSTED"; exit 4; }
  done
done
echo "RESULT slot=$SLOT nonces=$NONCES"
