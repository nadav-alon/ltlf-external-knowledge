# MONA validity of old <=> new; args: files *.eqX.mona
cd "$(dirname $0)"; for e in ${ENCS:-B C D E}; do ok=0; bad=0; for f in "$@"; do r=$(timeout 60 mona -q -n $f.eq$e.mona 2>&1; echo rc=$?); case "$r" in *"rc=0"*) ;; *) echo "NORUN $e $f $(echo $r | tail -c 150)"; bad=$((bad+1)); continue;; esac
 r=$(timeout 60 mona -q $f.eq$e.mona 2>&1); case "$r" in *"Formula is valid"*) ok=$((ok+1));; *) echo "NOTVALID $e $f"; bad=$((bad+1));; esac; done; echo "$e valid=$ok other=$bad"; done
