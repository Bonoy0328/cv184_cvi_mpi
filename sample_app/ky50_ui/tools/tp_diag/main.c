/* Use the same MIPI configuration, reset sequencing, stride and buffer
 * ownership as ky50_ui. The diagnostic runs locally, with or without Ethernet. */
#include "../../../ky50_sensor/display.c"
#include "diag.h"
#include <arpa/inet.h>
#include <linux/input.h>
#include <net/if.h>
#include <poll.h>
#include <sys/wait.h>

static struct diagnostic diag = {.rst = -1, .irq = -1, .event = -1};
static uint64_t started;
static bool display_failed;

static uint64_t now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static void update_ethernet(uint64_t now)
{
    static uint64_t next_check;
    if (now < next_check) return;
    next_check = now + 1000;
    diag.eth_link = false;
    diag.ipv4[0] = '\0';
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return;
    struct ifreq req = {.ifr_name = "eth0"};
    /* DHCP may leave the old address configured when the cable is removed. */
    if (ioctl(fd, SIOCGIFFLAGS, &req) == 0 &&
        (req.ifr_flags & IFF_UP) && (req.ifr_flags & IFF_RUNNING)) {
        diag.eth_link = true;
        if (ioctl(fd, SIOCGIFADDR, &req) == 0) {
            const struct sockaddr_in *addr = (const struct sockaddr_in *)&req.ifr_addr;
            if (addr->sin_addr.s_addr != INADDR_ANY)
                inet_ntop(AF_INET, &addr->sin_addr, diag.ipv4, sizeof(diag.ipv4));
        }
    }
    close(fd);
}

static void snapshot(void)
{
    const char *tmp = "/tmp/ky50-tp.ppm.tmp";
    FILE *f = fopen(tmp, "wb");
    if (!f) return;
    fprintf(f, "P6\n%u %u\n255\n", WIDTH, HEIGHT);
    for (unsigned y = 0; y < HEIGHT; ++y)
        fwrite(canvas + y * OUT_STRIDE, 3, WIDTH, f);
    int failed = ferror(f);
    if (!fclose(f) && !failed) rename(tmp, "/tmp/ky50-tp.ppm");
}

void show_progress(void)
{
    if (stopping || display_failed) return;
    update_ethernet(now_ms());
    struct gpiohandle_data gpio;
    if (!ioctl(reset_fd, GPIOHANDLE_GET_LINE_VALUES_IOCTL, &gpio))
        diag.rst = gpio.values[1];
    if (camera_display_begin()) {
        display_failed = true;
        return;
    }
    draw_page(&diag, canvas, OUT_STRIDE, (now_ms() - started) / 1000);
    if (status_requested) {
        status_requested = 0;
        snapshot();
    }
    if (camera_display_end()) display_failed = true;
}

static int irq_monitor(void)
{
    /* C19 is shared with an alternate clock function. Only listen in GPIO mode. */
    if ((pinmux[0x19c / 4] & 7) != 3) return -1;
    for (int i = 0; i < 16; ++i) {
        char path[64];
        snprintf(path, sizeof(path), "/dev/gpiochip%d", i);
        int fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0) continue;
        struct gpiochip_info info = {0};
        if (ioctl(fd, GPIO_GET_CHIPINFO_IOCTL, &info) || strcmp(info.label, "3022000.gpio")) {
            close(fd);
            continue;
        }
        struct gpioevent_request req = {
            .lineoffset = 19, .handleflags = GPIOHANDLE_REQUEST_INPUT,
            .eventflags = GPIOEVENT_REQUEST_FALLING_EDGE, .consumer_label = "ky50-tp-diag"
        };
        int rc = ioctl(fd, GPIO_GET_LINEEVENT_IOCTL, &req);
        close(fd);
        if (rc) return -1;
        if (fcntl(req.fd, F_SETFL, O_NONBLOCK) < 0) {
            close(req.fd);
            return -1;
        }
        return req.fd;
    }
    return -1;
}

static int load_driver(void)
{
    pid_t pid = fork();
    if (pid < 0) return -errno;
    if (!pid) {
        execl("/sbin/insmod", "insmod", "./ky50_touch.ko", (char *)NULL);
        _exit(127);
    }
    int status;
    while (waitpid(pid, &status, 0) < 0)
        if (errno != EINTR) return -errno;
    if (!WIFEXITED(status) || WEXITSTATUS(status)) return -ENODEV;
    for (int attempt = 0; attempt < 10; ++attempt) {
        for (int i = 0; i < 32; ++i) {
            char path[64], name[128] = {0};
            snprintf(path, sizeof(path), "/dev/input/event%d", i);
            int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
            if (fd < 0) continue;
            if (ioctl(fd, EVIOCGNAME(sizeof(name)), name) >= 0 &&
                !strcmp(name, "KY50 ST7102 Touchscreen")) {
                diag.event = i;
                printf("Input %s: %s\n", path, name);
                return fd;
            }
            close(fd);
        }
        usleep(50000);
    }
    return -ENOENT;
}

static void update_counters(void)
{
    FILE *f = fopen("/sys/bus/i2c/devices/1-0055/counters", "r");
    diag.stats_available = false;
    if (!f) return;
    diag.stats_available = fscanf(f, "%u %u %u %u %u %d", &diag.polls, &diag.updates,
                                  &diag.errors, &diag.consecutive, &diag.invalid, &diag.last_error) == 6;
    fclose(f);
}

static void touch_events(int fd)
{
    static int slot;
    static bool dropped;
    struct input_event events[64];
    ssize_t len = read(fd, events, sizeof(events));
    if (len < 0 && (errno == EINTR || errno == EAGAIN)) return;
    if (len <= 0) {
        diag.driver_error = -ENODEV;
        return;
    }
    for (size_t i = 0; i < (size_t)len / sizeof(events[0]); ++i) {
        const struct input_event *e = events + i;
        if (e->type == EV_SYN && e->code == SYN_DROPPED) {
            ++diag.lost;
            dropped = true;
            continue;
        }
        if (e->type == EV_SYN && e->code == SYN_REPORT) {
            if (dropped) {
                /* Recover contact state after an evdev overflow. */
                unsigned codes[] = {ABS_MT_TRACKING_ID, ABS_MT_POSITION_X, ABS_MT_POSITION_Y};
                for (unsigned k = 0; k < 3; ++k) {
                    int values[MAX_POINTS + 1] = {codes[k]};
                    if (ioctl(fd, EVIOCGMTSLOTS(sizeof(values)), values) < 0) continue;
                    for (int j = 0; j < diag.after.data[9] && j < MAX_POINTS; ++j) {
                        if (k == 0) diag.points[j].down = values[j + 1] >= 0;
                        if (k == 1) diag.points[j].x = values[j + 1];
                        if (k == 2) diag.points[j].y = values[j + 1];
                    }
                }
                struct input_absinfo current;
                if (ioctl(fd, EVIOCGABS(ABS_MT_SLOT), &current) == 0) slot = current.value;
                dropped = false;
            }
            unsigned n = 0;
            for (int j = 0; j < MAX_POINTS; ++j) {
                if (!diag.points[j].down) continue;
                if (!n) {
                    diag.x = diag.points[j].x;
                    diag.y = diag.points[j].y;
                }
                ++n;
            }
            if (n && !diag.active) ++diag.presses;
            if (!n && diag.active) ++diag.releases;
            diag.active = n;
            ++diag.reports;
        }
        if (dropped || e->type != EV_ABS) continue;
        if (e->code == ABS_MT_SLOT) slot = e->value;
        if (slot < 0 || slot >= MAX_POINTS) continue;
        struct point *p = &diag.points[slot];
        if (e->code == ABS_MT_TRACKING_ID) p->down = e->value >= 0;
        if (e->code == ABS_MT_POSITION_X) p->x = e->value;
        if (e->code == ABS_MT_POSITION_Y) p->y = e->value;
    }
}

static void monitor(void)
{
    int irq = irq_monitor();
    int input = load_driver();
    if (input < 0) diag.driver_error = input;
    diag.irq_available = irq >= 0;
    diag.phase = LIVE;
    printf("LIVE input=%d irq=%d reset_error=%d\n", input, irq, diag.reset_error);
    uint64_t next = 0;
    while (!stopping && !display_failed) {
        if (now_ms() >= next || status_requested) {
            struct gpiohandle_data level;
            if (irq >= 0 && !ioctl(irq, GPIOHANDLE_GET_LINE_VALUES_IOCTL, &level))
                diag.irq = level.values[0];
            if (input >= 0) update_counters();
            show_progress();
            next = now_ms() + (diag.active ? 35 : 200);
        }
        struct pollfd fds[] = {{input, POLLIN, 0}, {irq, POLLIN, 0}};
        int rc = poll(fds, 2, 30);
        if (rc < 0 && errno == EINTR) continue;
        if (rc < 0) break;
        if (fds[0].revents & POLLIN) {
            unsigned active = diag.active;
            touch_events(input);
            if (active != diag.active) next = 0;
        }
        if (input >= 0 && (diag.driver_error || (fds[0].revents & (POLLERR | POLLHUP | POLLNVAL)))) {
            close(input);
            input = -1;
            diag.driver_error = -ENODEV;
            diag.event = -1;
            diag.active = 0;
            memset(diag.points, 0, sizeof(diag.points));
        }
        if (fds[1].revents & POLLIN) {
            struct gpioevent_data edges[16];
            ssize_t len = read(irq, edges, sizeof(edges));
            if (len > 0) diag.falls += (size_t)len / sizeof(edges[0]);
        }
        if (fds[1].revents & (POLLERR | POLLHUP | POLLNVAL)) {
            close(irq);
            irq = -1;
            diag.irq_available = false;
        }
    }
    printf("polls=%u updates=%u errors=%u falls=%u down=%u up=%u reports=%u\n",
           diag.polls, diag.updates, diag.errors, diag.falls, diag.presses, diag.releases, diag.reports);
    if (input >= 0) close(input);
    if (irq >= 0) close(irq);
}

/* Keep LCD_RST high throughout. Read the AFE ID in a reproducible window
 * after reset, then boot the runtime firmware again after leaving ICP. */
static int reset_touch(void)
{
    if (gpio_set(reset_fd, 1, 0) || reset_delay(20) || gpio_set(reset_fd, 1, 1) || reset_delay(120)) {
        int error = -errno;
        gpio_set(reset_fd, 1, 1);
        return error;
    }
    return 0;
}

static void diagnose(void)
{
    diag.mux_ok = (pinmux[0x1a0 / 4] & 7) == 6 && (pinmux[0x1a4 / 4] & 7) == 6;
    show_progress();
    int fd = open("/dev/i2c-1", O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        diag.bus_error = -errno;
        return;
    }
    puts("Before maintenance");
    probe_runtime(fd, &diag.initial);
    diag.reset_error = reset_touch();
    if (!stopping && !diag.reset_error) check_controller(fd, &diag);
    diag.phase = RESET;
    show_progress();
    /* Returning from ICP requires a hardware reset. C25 stays released. */
    int rc = reset_touch();
    if (rc) diag.reset_error = rc;
    puts("After TP reset");
    if (!stopping) probe_runtime(fd, &diag.after);
    close(fd);
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    diag.standalone = argc == 1;
    diag.original_bound = argc == 2 && !strcmp(argv[1], "bound");
    if (!access("/sys/bus/i2c/devices/1-0055", F_OK) ||
        !access("/sys/bus/i2c/devices/1-0028", F_OK) ||
        !access("/sys/module/sitronix_ts", F_OK)) {
        fputs("Touch bus already owned\n", stderr);
        return 1;
    }
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGUSR1, request_status);
    started = now_ms();
    if (CVI_SYS_Init()) return 1;
    if (CVI_VB_Init()) {
        CVI_SYS_Exit();
        return 1;
    }
    int failed = camera_display_start();
    if (!failed) {
        diagnose();
        if (!stopping && !display_failed) monitor();
    }
    camera_display_stop();
    CVI_VB_Exit();
    CVI_SYS_Exit();
    return failed || display_failed;
}
