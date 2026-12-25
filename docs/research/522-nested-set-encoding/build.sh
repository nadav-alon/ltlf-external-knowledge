S=$(cd "$(dirname $0)/.." && pwd); O=$HOME/opt/spot-2.15.1; cd $S/w
for t in enc dump; do g++ -std=c++20 -O2 -w $t.cpp -I$S/r/include -I$O/include $S/b/libltlf_ek.a -L$O/lib -Wl,-rpath,$O/lib -lspot -lbddx -o $t || exit 1; done
