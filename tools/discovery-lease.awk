# SPDX-License-Identifier: GPL-2.0-only
# Input: local ip -o -4 addr output. Emit the sole eligible address locally.
function ipv4(s,    a,i,n) {
    if (split(s,a,".") != 4) return -1
    for (i=1;i<=4;i++) {
        if (a[i] !~ /^(0|[1-9][0-9]?[0-9]?)$/ || a[i]+0>255) return -1
        n=n*256+a[i]
    }
    return n
}
BEGIN {
    if (!iface || split(prefix,p,"/")!=2 || p[2] !~ /^(0|[1-9][0-9]?)$/ || p[2]>32) exit 1
    start=ipv4(p[1]); size=2^(32-p[2])
    if (start<0 || start%size!=0) exit 1
    if (exclude!="") {
        count=split(exclude,items,",")
        for (i=1;i<=count;i++) {
            if (ipv4(items[i])<0) exit 1
            blocked[items[i]]=1
        }
    }
    valid=1
}
$2==iface && $3=="inet" {
    seen++
    if (split($4,a,"/")!=2 || a[2]!=p[2] || a[1] in blocked) next
    value=ipv4(a[1])
    if (value<start || value>=start+size) next
    if (size>2 && (value==start || value==start+size-1)) next
    for (i=5;i<NF;i++) if ($i=="scope" && $(i+1)=="global") result=a[1]
}
END {
    if (!valid || seen!=1 || result=="") exit 1
    print result
}
