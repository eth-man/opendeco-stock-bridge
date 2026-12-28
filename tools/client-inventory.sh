#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Local client_access.read data source. Report authorized AP stations and
# bridge-learned clients on the selected Ethernet jack.
set -eu
[ "$#" = 5 ] || exit 2
bridge=$1 ap2=$2 ap5=$3 wired=$4 id_file=$5
for name in "$bridge" "$ap2" "$ap5" "$wired"; do
    case "$name" in ''|.*|-*|*[!A-Za-z0-9_.-]*) exit 2;; esac
    [ "${#name}" -le 15 ] || exit 2
done
[ "$ap2" != "$ap5" ] && [ "$bridge" != "$ap2" ] && [ "$bridge" != "$ap5" ] || exit 2
[ -f "$id_file" ] && [ ! -L "$id_file" ] && [ -s "$id_file" ] || exit 2
id_bytes=$(wc -c <"$id_file")
[ "$id_bytes" -ge 40 ] && [ "$id_bytes" -le 41 ] || exit 2
device_id=$(cat "$id_file")
case "$device_id" in *[!0123456789abcdefABCDEF]*) exit 2;; esac
[ "${#device_id}" = 40 ] || exit 2
raw_hex=$(od -An -tx1 -v "$id_file" | tr -d ' \n')
expected_hex=$(printf %s "$device_id" | od -An -tx1 -v | tr -d ' \n')
{ [ "$raw_hex" = "$expected_hex" ] || [ "$raw_hex" = "${expected_hex}0a" ]; } || exit 2
rows=
for iface in "$ap2" "$ap5"; do
    [ -d "/sys/class/net/$bridge/brif/$iface" ] || continue
    info=$(iw dev "$iface" info 2>/dev/null) || continue
    printf '%s\n' "$info" | grep -Eq '^[[:space:]]*type AP$' || continue
    mhz=$(printf '%s\n' "$info" | awk '$1=="channel" {gsub(/^\(/,"",$3);print $3}')
    case "$mhz" in
        24[0-9][0-9]) band=band2_4 ;;
        5[0-9][0-9][0-9]) band=band5 ;;
        *) continue ;;
    esac
    ifindex=$(cat "/sys/class/net/$iface/ifindex" 2>/dev/null) || continue
    case "$ifindex" in ""|*[!0-9]*) continue;; esac
    stations=$(iw dev "$iface" station dump 2>/dev/null) || continue
    [ "$(cat "/sys/class/net/$iface/ifindex" 2>/dev/null || :)" = "$ifindex" ] || continue
    [ -d "/sys/class/net/$bridge/brif/$iface" ] || continue
    part=$(printf '%s\n' "$stations" | awk -v iface="$iface" -v band="$band" -v ifindex="$ifindex" '
        function finish() {
            if (allowed && length(mac)==17 &&
                mac ~ /^[0-9A-F][0-9A-F]:[0-9A-F][0-9A-F]:[0-9A-F][0-9A-F]:[0-9A-F][0-9A-F]:[0-9A-F][0-9A-F]:[0-9A-F][0-9A-F]$/) {
                gsub(/:/,"-",mac); print mac,band,iface,ifindex,age
            }
        }
        $1=="Station" {
            finish(); mac=""; allowed=0; age="-"
            if ($3=="(on" && $4==iface ")") mac=toupper($2)
        }
        $1=="authorized:" && $2=="yes" { allowed=1 }
        $1=="connected" && $2=="time:" && $3 ~ /^[0-9]+$/ && $4=="seconds" { age=$3 }
        END { finish() }
    ')
    rows="$rows
$part"
done
observations=
state=/tmp/opendeco-ap-ingress/observed
state_dir=${state%/*}
owner_uid=$(id -u)
if [ -d "$state_dir" ] && [ ! -L "$state_dir" ] &&
   [ "$(stat -c '%u:%a' "$state_dir" 2>/dev/null || :)" = "$owner_uid:700" ] &&
   [ -f "$state" ] && [ ! -L "$state" ] &&
   [ "$(stat -c '%u:%a:%h' "$state" 2>/dev/null || :)" = "$owner_uid:600:1" ]; then
    observations=$(head -c 8193 "$state" 2>/dev/null) || observations=
    [ "${#observations}" -lt 8192 ] || observations=
fi
ap_fdb=
if [ -n "$observations" ]; then
    ap_fdb=$(bridge fdb show br "$bridge" 2>/dev/null | awk -v bridge="$bridge" '
        $2=="dev" && index($0," master " bridge) &&
            !/ permanent/ && !/ self/ && !/ local/ && !/ static/ && !/ sticky/ {print $1,$3}
    ') || ap_fdb=
fi
uptime=$(awk 'NR==1 {print int($1)}' /proc/uptime) || exit 1
case "$uptime" in ""|*[!0-9]*) exit 1;; esac
if [ -d "/sys/class/net/$bridge/brif/$wired" ] &&
   [ "$(cat "/sys/class/net/$wired/carrier")" = 1 ]; then
    wired_rows=$(bridge fdb show br "$bridge" | awk -v bridge="$bridge" -v wired="$wired" '
        $2=="dev" && $3==wired && index($0," master " bridge) &&
        !/ permanent/ && !/ self/ && !/ local/ &&
        (!/ static/ || / sticky/) {
            print toupper($1)
        }') || exit 1
else
    wired_rows=
fi
# Resolve only current, unambiguous IPv4 neighbors on the client bridge.
# DHCP names are optional: unknown is an empty string, never a made-up name.
neighbors=$(ip -4 neigh show dev "$bridge") || exit 1
now=$(date +%s) || exit 1
case "$now" in ""|*[!0-9]*) exit 1;; esac
{
    printf '%s\n' "$neighbors" | sed 's/^/N /'
    if [ -f /tmp/dhcp.leases ]; then
        sed 's/^/L /' /tmp/dhcp.leases
    fi
    printf '%s\n' "$rows" | sed 's/^/S /'
    printf '%s\n' "$wired_rows" | sed 's/^/W /'
    printf '%s\n' "$ap_fdb" | sed 's/^/F /'
    printf '%s\n' "$observations" | awk '$1=="H" || $1=="O"'
} | awk -v device_id="$device_id" -v now="$now" -v uptime="$uptime" -v ap2="$ap2" -v ap5="$ap5" '
    function macnorm(m) {
        m=toupper(m); gsub(/:/,"-",m)
        if (length(m)!=17 || m !~ /^[0-9A-F][0-9A-F]-[0-9A-F][0-9A-F]-[0-9A-F][0-9A-F]-[0-9A-F][0-9A-F]-[0-9A-F][0-9A-F]-[0-9A-F][0-9A-F]$/) return ""
        return m
    }
    function ipv4(s, a,n,i) {
        n=split(s,a,"."); if(n!=4) return 0
        for(i=1;i<=4;i++) if(a[i] !~ /^[0-9]+$/ || a[i]+0>255 || (length(a[i])>1 && substr(a[i],1,1)=="0")) return 0
        return a[1]+0>0 && a[1]+0<224 && a[1]+0!=127
    }
    $1=="N" {
        if (!ipv4($2) || $NF !~ /^(REACHABLE|STALE|DELAY|PROBE)$/) next
        m=""; for(j=3;j<NF;j++) if($j=="lladdr") m=macnorm($(j+1))
        if(m=="") next
        if(m in addr && addr[m]!=$2) badip[m]=1
        if($2 in owner && owner[$2]!=m) {badip[m]=1;badip[owner[$2]]=1}
        addr[m]=$2;owner[$2]=m
    }
    $1=="L" && NF==6 {
        m=macnorm($3)
        if(m=="" || !ipv4($4) || $2 !~ /^[0-9]+$/ || ($2!=0 && $2+0<=now+0)) next
        # Accept only a validated DHCP hostname associated with this MAC/IP.
        if($5=="*" || length($5)>253 || $5 !~ /^[A-Za-z0-9_][A-Za-z0-9_.-]*$/) next
        k=m SUBSEP $4
        if(k in host && host[k]!=$5) badhost[k]=1
        host[k]=$5
    }
    $1=="S" && NF==6 {
        m=$2
        if (!(m in mode)) order[++n]=m
        if (m in mode && (mode[m]!=$3 || iface[m]!=$4)) ambiguous[m]=1
        mode[m]=$3; wire[m]="wireless"; iface[m]=$4; ifindex[m]=$5
        # Kernel connected_time is the difference of two integer seconds.
        # Round the latest possible insertion time up by a full second.
        if ($6 ~ /^[0-9]+$/ && $6+0<=uptime+0) assoc[m]=uptime+1-$6
    }
    $1=="W" && NF==2 {
        m=macnorm($2)
        if (m=="") next
        if (!(m in mode)) order[++n]=m
        if (m in mode && mode[m]!="wired") ambiguous[m]=1
        mode[m]="wired"; wire[m]="wired"
    }
    $1=="F" && NF==3 {
        m=macnorm($2)
        if (m=="") next
        if (m in fdb && fdb[m]!=$3) badfdb[m]=1
        fdb[m]=$3
    }
    $1=="H" {
        headers++
        header_ok=(headers==1 && NF==3 && $2 ~ /^[0-9]+$/ && $3==1 &&
                   $2+0<=uptime+0 && uptime+0-$2+0<=3)
        cache_time=$2
    }
    $1=="O" {
        m=macnorm($3); ip=$4
        if (headers!=1 || NF!=6 || m=="" || !ipv4(ip) || $2 !~ /^[0-9]+$/ ||
            ($5!=ap2 && $5!=ap5) || $6 !~ /^[0-9]+$/ || $6+0<1) {
            malformed=1; next
        }
        if (!header_ok || $2+0>cache_time+0 || uptime+0-$2+0>30 ||
            ambiguous[m] || wire[m]!="wireless" ||
            !(m in assoc) || $2+0<assoc[m] || iface[m]!=$5 || ifindex[m]!=$6 ||
            fdb[m]!=$5 || badfdb[m]) next
        if (m in packet_ip && packet_ip[m]!=ip) packet_conflict[m]=1
        if (ip in packet_owner && packet_owner[ip]!=m) {
            packet_conflict[m]=1; packet_conflict[packet_owner[ip]]=1
        }
        packet_ip[m]=ip; packet_owner[ip]=m
    }
    END {
        if (header_ok && !malformed) for (m in packet_ip) {
            ip=packet_ip[m]
            if (packet_conflict[m] || (ip in owner && owner[ip]!=m) ||
                (m in addr && addr[m]!=ip)) badip[m]=1
            else if (!(m in addr)) addr[m]=ip
        }
        printf "["; sep=""
        for(i=1;i<=n;i++) {
            m=order[i]; if(ambiguous[m] || badip[m] ||
                            (wire[m]=="wireless" &&
                             (!header_ok || malformed || !(m in packet_ip) || packet_conflict[m] || !(m in addr)))) continue
            ip=(m in addr) ? addr[m] : ""
            k=m SUBSEP ip; h=(ip=="" || badhost[k]) ? "" : host[k]
            printf "%s{\"mac\":\"%s\",\"connection_type\":\"%s\",\"wire_type\":\"%s\",\"device_id\":\"%s\",\"ip\":\"%s\",\"hostname\":\"%s\",\"client_type\":0,\"source_type\":0,\"network_type\":0,\"device_level\":1,\"is_guest\":0}",sep,m,mode[m],wire[m],device_id,ip,h;sep=","
        }
        print "]"
    }'
