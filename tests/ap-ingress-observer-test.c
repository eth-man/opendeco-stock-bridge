/* SPDX-License-Identifier: GPL-2.0-only */
#define OBSERVER_TEST
#include "../tools/ap-ingress-observer.c"
#include <assert.h>
#include <sys/wait.h>

#define NET UINT32_C(0xc0000200)
#define MASK UINT32_C(0xffffff00)

static void frame(uint8_t *data, unsigned ip)
{
    memset(data, 0, 64);
    memset(data, 255, 6);
    data[6] = 2;
    data[11] = (uint8_t)ip;
    data[12] = 8;
    data[14] = 0x45;
    data[17] = 50;
    data[26] = 192;
    data[28] = 2;
    data[29] = (uint8_t)ip;
}

static void decode_tests(void)
{
    uint8_t data[64];
    struct observation result = {0};
    frame(data, 21);
    assert(decode(data, 34, NET, MASK, &result) && result.ip == NET + 21);
    assert(!decode(data, 33, NET, MASK, &result));
    data[29] = 255;
    assert(!decode(data, 34, NET, MASK, &result));
    data[29] = 0;
    assert(!decode(data, 34, NET, MASK, &result));
    data[26] = 203;
    assert(!decode(data, 34, NET, MASK, &result));
    frame(data, 21);
    data[6] = 3;
    assert(!decode(data, 34, NET, MASK, &result));
    frame(data, 21);
    data[13] = 6;
    data[14] = 0; data[15] = 1; data[16] = 8; data[17] = 0;
    data[18] = 6; data[19] = 4; data[20] = 0; data[21] = 1;
    memcpy(data + 22, data + 6, 6);
    data[28] = 192; data[29] = 0; data[30] = 2; data[31] = 21;
    assert(decode(data, 42, NET, MASK, &result) && result.ip == NET + 21);
    assert(!decode(data, 41, NET, MASK, &result));
    data[22] = 4;
    assert(!decode(data, 42, NET, MASK, &result));
}

static void cache_tests(void)
{
    struct cache cache = {0};
    struct observation value = {.seen = 40, .ap = 0, .ifindex = 9, .mac = {2}};
    for (unsigned i = 0; i < CAPACITY; i++) {
        value.ip = NET + 1 + i;
        store(&cache, &value, 40);
    }
    assert(!cache.overflow_at);
    value.ip = NET + 100;
    store(&cache, &value, 41);
    assert(cache.overflow_at == 41);
    value.seen = 72;
    store(&cache, &value, 72);
    assert(cache.entries[0].ip == value.ip && !fresh(cache.overflow_at, 72));
    assert(!fresh(73, 72) && !fresh(41, 72) && fresh(42, 72));
}

static void transmit(unsigned ifindex, uint8_t kind, unsigned source)
{
    int fd = socket(AF_PACKET, SOCK_RAW | SOCK_CLOEXEC, htons(ETH_P_ALL));
    assert(fd >= 0);
    struct sockaddr_ll addr = {.sll_family = AF_PACKET, .sll_protocol = htons(ETH_P_ALL),
                               .sll_ifindex = (int)ifindex, .sll_halen = 6};
    uint8_t data[64];
    frame(data, source);
    data[13] = kind;
    memcpy(addr.sll_addr, data, 6);
    assert(sendto(fd, data, sizeof(data), 0, (struct sockaddr *)&addr, sizeof(addr)) == sizeof(data));
    close(fd);
}

static void rebind_test(unsigned ap, unsigned peer)
{
    struct cache cache = {0};
    struct port ports[2] = {{.fd = -1}, {.fd = -1}};
    int monitor = open_notifications();
    assert(monitor >= 0);
    int64_t base = 10 * NS_PER_SECOND;
    assert(!reconcile(&ports[0], &cache, 0, ap, base));
    assert(!reconcile(&ports[0], &cache, 0, 0, base + NS_PER_SECOND));
    assert(!reconcile(&ports[0], &cache, 0, ap, base + 2 * NS_PER_SECOND));
    assert(ports[0].fd < 0);
    assert(reconcile(&ports[0], &cache, 0, ap, base + 4 * NS_PER_SECOND));
    transmit(peer, 0, 30);
    struct pollfd rx = {.fd = ports[0].fd, .events = POLLIN};
    assert(poll(&rx, 1, 1000) == 1);
    receive(ports[0].fd, 0, ap, NET, MASK, &cache);
    assert(cache.entries[0].ip == NET + 30);
    cache.entries[1] = cache.entries[0];
    cache.entries[1].ap = 1;
    assert(system("ip link set testap down && ip link set testap up") == 0);
    struct pollfd events = {.fd = monitor, .events = POLLIN};
    assert(poll(&events, 1, 1000) == 1);
    assert(read_notifications(monitor, ports) & 1);
    reset_port(&ports[0], &cache, 0);
    assert(!cache.entries[0].seen && cache.entries[1].seen && ports[0].fd == -1);
    assert(!reconcile(&ports[0], &cache, 0, ap, base + 5 * NS_PER_SECOND));
    assert(reconcile(&ports[0], &cache, 0, ap, base + 7 * NS_PER_SECOND));
    assert(system("ip link del testap && ip link add testap type veth peer name testpeer && "
                  "ip link set testap master testbr && ip link set testap up && ip link set testpeer up") == 0);
    unsigned replacement = if_nametoindex("testap");
    assert(replacement && replacement != ap);
    assert(reconcile(&ports[0], &cache, 0, replacement, base + 8 * NS_PER_SECOND));
    assert(ports[0].fd == -1);
    assert(reconcile(&ports[0], &cache, 0, replacement, base + 10 * NS_PER_SECOND));
    transmit(if_nametoindex("testpeer"), 0, 31);
    rx.fd = ports[0].fd;
    assert(poll(&rx, 1, 1000) == 1);
    receive(rx.fd, 0, replacement, NET, MASK, &cache);
    assert(cache.entries[0].ip == NET + 31 && cache.entries[0].ifindex == replacement);
    reset_port(&ports[0], &cache, 0);
    close(monitor);
    puts("PASS link notification, same-ifindex flap, replacement-ifindex settle/rebind, AP cache invalidation and separate AP history");
}

static void parent_exit_test(void)
{
    int result[2];
    assert(pipe(result) == 0);
    pid_t parent = fork();
    assert(parent >= 0);
    if (!parent) {
        close(result[0]);
        int ready[2];
        assert(pipe(ready) == 0);
        pid_t expected_parent = getpid();
        pid_t observer = fork();
        assert(observer >= 0);
        if (!observer) {
            close(ready[0]);
            assert(follow_parent(expected_parent));
            assert(write(ready[1], "r", 1) == 1);
            close(ready[1]);
            for (unsigned attempt = 0; !stopping && attempt < 40; attempt++)
                usleep(25000);
            if (stopping) assert(write(result[1], "s", 1) == 1);
            _exit(stopping ? 0 : 1);
        }
        close(ready[1]);
        char marker;
        assert(read(ready[0], &marker, 1) == 1 && marker == 'r');
        _exit(0);
    }
    close(result[1]);
    struct pollfd ready = {.fd = result[0], .events = POLLIN};
    assert(poll(&ready, 1, 2000) == 1);
    char marker;
    assert(read(result[0], &marker, 1) == 1 && marker == 's');
    close(result[0]);
    int status;
    assert(waitpid(parent, &status, 0) == parent && status == 0);
    puts("PASS kernel parent-death signal reaches owned observer");
}

int main(int argc, char **argv)
{
    assert(argc == 1 || (argc == 2 && !strcmp(argv[1], "--unit")));
    decode_tests();
    cache_tests();
    uint32_t net, mask;
    assert(range("192.0.2.0/24", &net, &mask) && net == NET && mask == MASK);
    assert(!range("192.0.2.1/24", &net, &mask));
    assert(interface_name("testap") && interface_name("testbr"));
    assert(!interface_name("../bad") && !interface_name("bad/name"));
    strcpy(bridge_name, "testbr");
    strcpy(ap_names[0], "testap");
    strcpy(ap_names[1], "otherap");
    if (argc == 2) {
        puts("PASS header decoding, cache expiry and interface input checks");
        return 0;
    }
    unsigned ap = if_nametoindex("testap"), peer = if_nametoindex("testpeer");
    assert(ap && peer);
    int fd = bind_ap(ap);
    assert(fd >= 0);
    struct pollfd poll_fd = {.fd = fd, .events = POLLIN};
    transmit(ap, 0, 24);
    transmit(peer, 0x86, 25);
    assert(poll(&poll_fd, 1, 200) == 0);
    transmit(peer, 0, 21);
    assert(poll(&poll_fd, 1, 1000) == 1);
    struct cache cache = {0};
    receive(fd, 1, ap, NET, MASK, &cache);
    assert(cache.entries[0].ip == NET + 21 && cache.entries[0].ifindex == ap);
    transmit(peer, 0, 27);
    assert(poll(&poll_fd, 1, 1000) == 1);
    sleep(2);
    receive(fd, 1, ap, NET, MASK, &cache);
    assert(!cache.entries[1].seen);
    close(fd);
    puts("PASS native isolated bridge: ingress IPv4 accepted, egress and non-IP filtered, delayed packet rejected; decoder and capacity checks passed");
    rebind_test(ap, peer);
    parent_exit_test();
}
