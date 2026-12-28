/* SPDX-License-Identifier: GPL-2.0-only */
/* Receive-only cache for source IPs actually seen on two selected APs. */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/filter.h>
#include <linux/if_packet.h>
#include <linux/rtnetlink.h>
#include <net/ethernet.h>
#include <net/if.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define STATE "/tmp/opendeco-ap-ingress"
#define CAPACITY 64
#define TTL 30
#define NS_PER_SECOND INT64_C(1000000000)

static char ap_names[2][IFNAMSIZ];
static char bridge_name[IFNAMSIZ];
static volatile sig_atomic_t stopping;

struct observation {
    uint8_t mac[6];
    uint32_t ip;
    unsigned ifindex;
    unsigned ap;
    int64_t seen;
};

struct cache {
    struct observation entries[CAPACITY];
    int64_t overflow_at;
};

struct port {
    int fd;
    unsigned bound;
    unsigned pending;
    int64_t eligible_at;
    int64_t next_read_at;
};

static void stop(int sig)
{
    (void)sig;
    stopping = 1;
}

static bool follow_parent(long parent)
{
    struct sigaction sa = { .sa_handler = stop };
    sigemptyset(&sa.sa_mask);
    return !sigaction(SIGINT, &sa, NULL) && !sigaction(SIGTERM, &sa, NULL) &&
           !sigaction(SIGHUP, &sa, NULL) && !prctl(PR_SET_PDEATHSIG, (unsigned long)SIGTERM, 0L, 0L, 0L) &&
           getppid() == (pid_t)parent;
}

static int64_t clock_ns(clockid_t clock)
{
    struct timespec ts;
    if (clock_gettime(clock, &ts)) return -1;
    return (int64_t)ts.tv_sec * NS_PER_SECOND + ts.tv_nsec;
}

static unsigned be16(const uint8_t *p)
{
    return ((unsigned)p[0] << 8) | p[1];
}

static bool decode(const uint8_t *frame, size_t len, uint32_t net, uint32_t mask,
                   struct observation *output)
{
    if (len < 14 || (frame[6] & 1) || !memcmp(frame + 6, "\0\0\0\0\0\0", 6))
        return false;
    const uint8_t *address;
    switch (be16(frame + 12)) {
    case ETH_P_IP:
        if (len < 34 || frame[14] != 0x45 || be16(frame + 16) < 20)
            return false;
        address = frame + 26;
        break;
    case ETH_P_ARP:
        if (len < 42 || be16(frame + 14) != 1 || be16(frame + 16) != ETH_P_IP ||
            frame[18] != 6 || frame[19] != 4 ||
            (be16(frame + 20) != 1 && be16(frame + 20) != 2) ||
            memcmp(frame + 6, frame + 22, 6)) return false;
        address = frame + 28;
        break;
    default:
        return false;
    }
    uint32_t ip;
    memcpy(&ip, address, sizeof(ip));
    ip = ntohl(ip);
    uint32_t host = ip & ~mask;
    if ((ip & mask) != net || !host || host == ~mask ||
        ip >> 24 == 0 || ip >> 24 == 127 || ip >> 24 >= 224) return false;
    output->ip = ip;
    memcpy(output->mac, frame + 6, 6);
    return true;
}

static bool fresh(int64_t seen, int64_t now)
{
    return seen > 0 && seen <= now && now - seen <= TTL;
}

static void store(struct cache *cache, const struct observation *value, int64_t now)
{
    struct observation *empty = NULL;
    for (size_t i = 0; i < CAPACITY; i++) {
        struct observation *entry = &cache->entries[i];
        if (!fresh(entry->seen, now)) {
            if (!empty) empty = entry;
            continue;
        }
        if (entry->ip == value->ip && entry->ap == value->ap &&
            entry->ifindex == value->ifindex && !memcmp(entry->mac, value->mac, 6)) {
            if (value->seen > entry->seen) entry->seen = value->seen;
            return;
        }
    }
    if (empty) *empty = *value;
    else cache->overflow_at = now;
}

static bool publish(int directory, const struct cache *cache, int64_t now)
{
    int fd = openat(directory, "next", O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (fd < 0) return false;
    FILE *file = fdopen(fd, "w");
    if (!file) {
        close(fd);
        unlinkat(directory, "next", 0);
        return false;
    }
    bool usable = !fresh(cache->overflow_at, now);
    fprintf(file, "H %lld %d\n", (long long)now, usable);
    for (size_t i = 0; usable && i < CAPACITY; i++) {
        const struct observation *e = &cache->entries[i];
        if (!fresh(e->seen, now)) continue;
        fprintf(file, "O %lld %02X-%02X-%02X-%02X-%02X-%02X %u.%u.%u.%u %s %u\n",
                (long long)e->seen, e->mac[0], e->mac[1], e->mac[2],
                e->mac[3], e->mac[4], e->mac[5],
                e->ip >> 24, (e->ip >> 16) & 255, (e->ip >> 8) & 255, e->ip & 255,
                ap_names[e->ap], e->ifindex);
    }
    bool ok = !ferror(file);
    if (fclose(file)) ok = false;
    if (ok && !renameat(directory, "next", directory, "observed")) return true;
    unlinkat(directory, "next", 0);
    return false;
}

static int bind_ap(unsigned ifindex)
{
    struct sock_filter instructions[] = {
        BPF_STMT(BPF_LD | BPF_H | BPF_ABS, 12),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, ETH_P_IP, 2, 0),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, ETH_P_ARP, 2, 0),
        BPF_STMT(BPF_RET | BPF_K, 0),
        BPF_STMT(BPF_RET | BPF_K, 34),
        BPF_STMT(BPF_RET | BPF_K, 42),
    };
    struct sock_fprog filter = { .len = sizeof(instructions) / sizeof(instructions[0]),
                                 .filter = instructions };
    /* Start with protocol 0 so no unfiltered traffic queues before bind. */
    int fd = socket(AF_PACKET, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) return -1;
    int one = 1;
    int receive_buffer = 8192;
    struct sockaddr_ll addr = { .sll_family = AF_PACKET, .sll_protocol = htons(ETH_P_ALL),
                                .sll_ifindex = (int)ifindex };
    if (setsockopt(fd, SOL_SOCKET, SO_ATTACH_FILTER, &filter, sizeof(filter)) ||
        setsockopt(fd, SOL_SOCKET, SO_TIMESTAMPNS, &one, sizeof(one)) ||
        setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &receive_buffer, sizeof(receive_buffer)) ||
        setsockopt(fd, SOL_PACKET, PACKET_IGNORE_OUTGOING, &one, sizeof(one)) ||
        bind(fd, (struct sockaddr *)&addr, sizeof(addr))) {
        close(fd);
        return -1;
    }
    return fd;
}

static int64_t arrival_seconds(struct msghdr *message)
{
    for (struct cmsghdr *cmsg = CMSG_FIRSTHDR(message); cmsg; cmsg = CMSG_NXTHDR(message, cmsg)) {
        if (cmsg->cmsg_level != SOL_SOCKET || cmsg->cmsg_type != SCM_TIMESTAMPNS ||
            cmsg->cmsg_len < CMSG_LEN(sizeof(struct timespec))) continue;
        struct timespec arrival;
        memcpy(&arrival, CMSG_DATA(cmsg), sizeof(arrival));
        int64_t real = clock_ns(CLOCK_REALTIME);
        int64_t boot = clock_ns(CLOCK_BOOTTIME);
        int64_t age = real - ((int64_t)arrival.tv_sec * NS_PER_SECOND + arrival.tv_nsec);
        /* Drop queued packets rather than stamping old arrivals with new uptime. */
        if (real < 0 || boot < 0 || age < 0 || age > NS_PER_SECOND || boot < age) return -1;
        return (boot - age) / NS_PER_SECOND;
    }
    return -1;
}

static void receive(int fd, unsigned ap, unsigned ifindex, uint32_t net, uint32_t mask,
                    struct cache *cache)
{
    for (unsigned i = 0; i < 32; i++) {
        uint8_t bytes[42];
        struct sockaddr_ll addr = {0};
        union { struct cmsghdr align; char data[CMSG_SPACE(sizeof(struct timespec))]; } control;
        struct iovec iov = { .iov_base = bytes, .iov_len = sizeof(bytes) };
        struct msghdr message = { .msg_name = &addr, .msg_namelen = sizeof(addr),
                                  .msg_iov = &iov, .msg_iovlen = 1,
                                  .msg_control = control.data, .msg_controllen = sizeof(control.data) };
        ssize_t length = recvmsg(fd, &message, MSG_DONTWAIT);
        if (length < 0) return;
        if (addr.sll_ifindex != (int)ifindex || addr.sll_pkttype == PACKET_OUTGOING ||
            (message.msg_flags & (MSG_TRUNC | MSG_CTRUNC))) continue;
        struct observation value = { .ap = ap, .ifindex = ifindex };
        if (!decode(bytes, (size_t)length, net, mask, &value)) continue;
        value.seen = arrival_seconds(&message);
        int64_t now = clock_ns(CLOCK_BOOTTIME) / NS_PER_SECOND;
        if (fresh(value.seen, now)) store(cache, &value, now);
    }
}

static unsigned get_ap(unsigned i)
{
    char path[96];
    snprintf(path, sizeof(path), "/sys/class/net/%s/brif/%s", bridge_name, ap_names[i]);
    if (access(path, F_OK)) return 0;
    unsigned first = if_nametoindex(ap_names[i]);
    if (!first) return 0;
    const char *const attributes[] = {"carrier", "brport/state"};
    const int expected[] = {'1', '3'};
    for (size_t j = 0; j < sizeof(attributes) / sizeof(attributes[0]); j++) {
        snprintf(path, sizeof(path), "/sys/class/net/%s/%s", ap_names[i], attributes[j]);
        FILE *file = fopen(path, "r");
        if (!file) return 0;
        bool matches = fgetc(file) == expected[j] && fgetc(file) == '\n';
        fclose(file);
        if (!matches) return 0;
    }
    return if_nametoindex(ap_names[i]) == first ? first : 0;
}

static void reset_port(struct port *port, struct cache *cache, unsigned ap)
{
    if (port->fd >= 0) close(port->fd);
    *port = (struct port){ .fd = -1 };
    for (size_t i = 0; i < CAPACITY; i++)
        if (cache->entries[i].ap == ap) cache->entries[i].seen = 0;
}

static bool reconcile(struct port *port, struct cache *cache, unsigned ap,
                      unsigned index, int64_t now)
{
    bool changed = false;
    if (port->bound && index != port->bound) {
        reset_port(port, cache, ap);
        changed = true;
    }
    if (!index) {
        port->pending = 0;
        return changed;
    }
    if (port->bound) return changed;
    if (port->pending != index) {
        port->pending = index;
        port->eligible_at = now + 2 * NS_PER_SECOND;
        return changed;
    }
    if (now < port->eligible_at) return changed;
    int fd = bind_ap(index);
    if (fd < 0) {
        port->eligible_at = now + 2 * NS_PER_SECOND;
        return changed;
    }
    port->fd = fd;
    port->bound = index;
    return true;
}

static int open_notifications(void)
{
    int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_ROUTE);
    if (fd < 0) return -1;
    const struct sockaddr_nl local = { .nl_family = AF_NETLINK, .nl_groups = RTMGRP_LINK };
    if (bind(fd, (const struct sockaddr *)&local, sizeof(local))) {
        close(fd);
        return -1;
    }
    return fd;
}

static unsigned changed_links(struct nlmsghdr *header, int bytes, const struct port ports[2])
{
    unsigned changed = 0;
    for (; NLMSG_OK(header, bytes); header = NLMSG_NEXT(header, bytes)) {
        if (header->nlmsg_type == NLMSG_OVERRUN || header->nlmsg_type == NLMSG_ERROR)
            return 3;
        if (header->nlmsg_type != RTM_NEWLINK && header->nlmsg_type != RTM_DELLINK) continue;
        if (header->nlmsg_len < NLMSG_LENGTH(sizeof(struct ifinfomsg))) return 3;
        const struct ifinfomsg *info = NLMSG_DATA(header);
        if (info->ifi_index <= 0) return 3;
        unsigned index = (unsigned)info->ifi_index;
        for (unsigned i = 0; i < 2; i++)
            if (index == ports[i].bound || index == ports[i].pending) changed |= 1U << i;
        int attr_bytes = (int)IFLA_PAYLOAD(header);
        for (const struct rtattr *attribute = IFLA_RTA(info); RTA_OK(attribute, attr_bytes);
             attribute = RTA_NEXT(attribute, attr_bytes)) {
            if (attribute->rta_type != IFLA_IFNAME) continue;
            for (unsigned i = 0; i < 2; i++) {
                size_t name_size = strlen(ap_names[i]) + 1;
                if (RTA_PAYLOAD(attribute) == name_size && !memcmp(RTA_DATA(attribute), ap_names[i], name_size))
                    changed |= 1U << i;
            }
        }
        if (attr_bytes) return 3;
    }
    return bytes ? 3 : changed;
}

static unsigned read_notifications(int fd, const struct port ports[2])
{
    unsigned changed = 0;
    for (unsigned i = 0; i < 32; i++) {
        union { struct nlmsghdr header; uint8_t bytes[8192]; } buffer;
        struct sockaddr_nl source = {0};
        struct iovec iov = {buffer.bytes, sizeof(buffer.bytes)};
        struct msghdr message = { .msg_name = &source, .msg_namelen = sizeof(source),
                                  .msg_iov = &iov, .msg_iovlen = 1 };
        ssize_t result = recvmsg(fd, &message, MSG_DONTWAIT);
        if (result < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return changed;
        if (result < 0 && errno == EINTR) continue;
        if (result <= 0 || (message.msg_flags & MSG_TRUNC)) return 3;
        if (source.nl_family != AF_NETLINK || source.nl_pid != 0) continue;
        changed |= changed_links(&buffer.header, (int)result, ports);
    }
    return 3; /* Keep no history if the notification queue is busy or overrun. */
}

static bool interface_name(const char *name)
{
    size_t length = strnlen(name, IFNAMSIZ);
    if (!length || length == IFNAMSIZ || name[0] == '-' || name[0] == '.') return false;
    for (size_t i = 0; i < length; i++) {
        char c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.')) return false;
    }
    return true;
}

static bool range(const char *input, uint32_t *net, uint32_t *mask)
{
    char ip[INET_ADDRSTRLEN];
    const char *slash = strchr(input, '/');
    if (!slash || slash == input || (size_t)(slash - input) >= sizeof(ip)) return false;
    memcpy(ip, input, (size_t)(slash - input));
    ip[slash - input] = '\0';
    char *end;
    long prefix = strtol(slash + 1, &end, 10);
    struct in_addr address;
    if (*end || prefix < 8 || prefix > 30 || inet_pton(AF_INET, ip, &address) != 1) return false;
    *mask = UINT32_MAX << (32 - prefix);
    *net = ntohl(address.s_addr);
    return (*net & *mask) == *net;
}

#ifndef OBSERVER_TEST
int main(int argc, char **argv)
{
    uint32_t net, mask;
    if (argc != 7 || strcmp(argv[1], "--follow") || geteuid() ||
        !range(argv[2], &net, &mask) || !interface_name(argv[4]) ||
        !interface_name(argv[5]) || !interface_name(argv[6]) ||
        !strcmp(argv[5], argv[6]) || !strcmp(argv[4], argv[5]) ||
        !strcmp(argv[4], argv[6])) return 2;
    strcpy(bridge_name, argv[4]);
    strcpy(ap_names[0], argv[5]);
    strcpy(ap_names[1], argv[6]);
    char *end;
    long parent = strtol(argv[3], &end, 10);
    if (*end || parent <= 1 || parent > INT32_MAX) return 2;
    umask(077);
    if (!follow_parent(parent)) return 3;
    if (mkdir(STATE, 0700) && errno != EEXIST) return 3;
    int directory = open(STATE, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    struct stat metadata;
    if (directory < 0) return 3;
    if (fstat(directory, &metadata) || metadata.st_uid || (metadata.st_mode & 0777) != 0700) {
        close(directory);
        return 3;
    }
    int lock = openat(directory, "lock", O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (lock < 0 || fstat(lock, &metadata) || !S_ISREG(metadata.st_mode) || metadata.st_uid ||
        metadata.st_nlink != 1 || (metadata.st_mode & 0777) != 0600 || flock(lock, LOCK_EX | LOCK_NB)) {
        if (lock >= 0) close(lock);
        close(directory);
        return 3;
    }
    struct port ports[2] = {{ .fd = -1 }, { .fd = -1 }};
    struct cache cache = {0};
    int notifications = -1;
    int rc = 4;
    if ((unlinkat(directory, "next", 0) && errno != ENOENT) ||
        (unlinkat(directory, "observed", 0) && errno != ENOENT)) goto cleanup;
    notifications = open_notifications();
    if (notifications < 0) goto cleanup;
    int64_t previous = -1;
    bool dirty = true;
    while (!stopping) {
        int64_t now_ns = clock_ns(CLOCK_BOOTTIME);
        if (now_ns < 0) goto cleanup;
        int64_t now = now_ns / NS_PER_SECOND;
        unsigned indices[2] = {get_ap(0), get_ap(1)};
        if (indices[0] && indices[0] == indices[1]) indices[0] = indices[1] = 0;
        for (unsigned i = 0; i < 2; i++)
            if (reconcile(&ports[i], &cache, i, indices[i], now_ns)) dirty = true;
        if (dirty || now != previous) {
            if (!publish(directory, &cache, now)) goto cleanup;
            dirty = false;
            previous = now;
        }
        struct pollfd sockets[] = {{ .fd = notifications, .events = POLLIN },
                                   { .fd = -1, .events = POLLIN },
                                   { .fd = -1, .events = POLLIN }};
        for (unsigned i = 0; i < 2; i++)
            if (now_ns >= ports[i].next_read_at) sockets[i + 1].fd = ports[i].fd;
        int ready = poll(sockets, 3, 100);
        if (ready < 0 && errno == EINTR) continue;
        if (ready < 0) goto cleanup;
        if (sockets[0].revents & (POLLHUP | POLLNVAL)) goto cleanup;
        unsigned changed = 0;
        if (sockets[0].revents & (POLLIN | POLLERR))
            changed = read_notifications(notifications, ports);
        for (unsigned i = 0; i < 2; i++) {
            short events = sockets[i + 1].revents;
            if ((changed & (1U << i)) || (events & (POLLERR | POLLHUP | POLLNVAL)) ||
                ((events & POLLIN) && get_ap(i) != ports[i].bound)) {
                reset_port(&ports[i], &cache, i);
                dirty = true;
            } else if (events & POLLIN) {
                receive(ports[i].fd, i, ports[i].bound, net, mask, &cache);
                int64_t handled_at = clock_ns(CLOCK_BOOTTIME);
                if (handled_at < 0) goto cleanup;
                ports[i].next_read_at = handled_at + NS_PER_SECOND / 10;
            }
        }
    }
    rc = 0;
cleanup:
    for (unsigned i = 0; i < 2; i++) reset_port(&ports[i], &cache, i);
    if (notifications >= 0) close(notifications);
    if ((unlinkat(directory, "next", 0) && errno != ENOENT) ||
        (unlinkat(directory, "observed", 0) && errno != ENOENT)) rc = 4;
    close(lock);
    close(directory);
    return rc;
}
#endif
