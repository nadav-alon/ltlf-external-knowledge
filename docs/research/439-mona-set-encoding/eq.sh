# For each rnd/N.mona: convert to set-variable form, ask MONA whether FO <=> SO is valid.
ok=0; bad=0
for f in rnd/*.mona; do
  python3 -I so.py $f $f.so 2>/dev/null || { echo "PARSEFAIL $f"; bad=$((bad+1)); continue; }
  hdr=$(head -n -1 $f); fo=$(tail -1 $f | sed 's/;$//'); so=$(tail -1 $f.so | sed 's/;$//')
  printf '%s\n(%s) <=> (%s);\n' "$hdr" "$fo" "$so" > $f.eq
  if timeout 60 mona -q $f.eq 2>&1 | grep -q 'Formula is valid'; then ok=$((ok+1)); else echo "NOTVALID $f"; bad=$((bad+1)); fi
done
echo "ok=$ok bad=$bad"
