/* phone_texts_cave_test.c - the notify cave's value / text service (sdk/runtime/nt.asm, NT_SVC) run on this PC at its real
 * address, with stand-ins for the game functions it calls. Each is entered through a stub that checks the stack is aligned
 * as the game expects (rsp 8 mod 16 at a function's entry): off by 8, the game crashes the first time it saves an xmm
 * register. usage: phone_texts_cave_test <nt.bin> (tests/phone_texts_test.py) */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fflush(stdout); _exit(1); } } while (0)
#define CTL     0x8073e000ull
#define NT_BODY 0x805ae200ull
#define TXT   (CTL + 0x140)
#define VS1   (CTL + 0x420)
#define VS2   (CTL + 0x424)
#define VDONE (CTL + 0x428)
#define VDATA (CTL + 0x440)
#define TREQ  (CTL + 0x500)
#define TDST  (CTL + 0x520)
#define NCNT  (CTL + 0xf24)
#define ATYPE (CTL + 0xf88)
#define AENT  (CTL + 0xfd8)
#define RAWTY 0xeab69a0ull
#define HEAP  0xf000100000ull   /* the script heap: the cave takes only 0xf0xxxxxxxx */
#define OBJ   (HEAP + 0x100)
#define TYPE  0x12345678ull
#define U32(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define U64(a) (*(volatile uint64_t *)(uintptr_t)(a))

static void map(uint64_t a, size_t n) {
    void *p = mmap((void *)(a & ~0xfffull), n, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (p == MAP_FAILED) { perror("mmap"); exit(2); }
}
static void off_by_8(void) { printf("FAIL: the game is called with the stack off by 8\n"); fflush(stdout); _exit(1); }
static void stub(uint64_t at, void *fn) {   // lea eax, [rsp]; and eax, 15; cmp eax, 8; movabs rax, fn; je +16; and rsp, -16; movabs rax, off_by_8; call rax; jmp rax
    uint8_t s[] = {0x8d, 0x04, 0x24, 0x83, 0xe0, 0x0f, 0x83, 0xf8, 0x08, 0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0x74, 0x10,
                   0x48, 0x83, 0xe4, 0xf0, 0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xd0, 0xff, 0xe0};
    uint64_t f = (uint64_t)(uintptr_t)fn, b = (uint64_t)(uintptr_t)off_by_8;
    memcpy(s + 11, &f, 8); memcpy(s + 27, &b, 8); memcpy((void *)(uintptr_t)at, s, sizeof s);
}
static int n_str, n_empty, n_notice; static uint64_t told[32]; static char last[0x80];
static uint64_t raw(void) { uint64_t *p = calloc(1, 32); p[0] = RAWTY; return (uint64_t)(uintptr_t)p; }
static void fake_str(uint64_t *tmp, const char *s) { n_str++; strcpy(last, s); *tmp = raw(); }
static void fake_empty(uint64_t *tmp) { n_empty++; *tmp = raw(); }
static void fake_notice(uint64_t **ctx) { CHECK(n_notice < 32); told[n_notice++] = ctx[0][0]; }
static void run(void) { ((void (*)(void))(uintptr_t)(NT_BODY + 0x768))(); }

int main(int argc, char **argv) {
    if (argc != 2) { fprintf(stderr, "usage: %s nt.bin\n", argv[0]); return 2; }
    map(CTL, 0x2000); map(0x805ae000, 0x2000); map(HEAP, 0x1000);
    map(0x4017000, 0x1000); map(0x13ac000, 0x1000); map(0x7160000, 0x1000); map(0xebc5000, 0x1000);
    FILE *fp = fopen(argv[1], "rb"); if (!fp) { perror(argv[1]); return 2; }
    CHECK(fread((void *)(uintptr_t)NT_BODY, 1, 0x770, fp) > 0x768); fclose(fp);
    stub(0x40179e0, (void *)fake_str); stub(0x13ac190, (void *)fake_empty); stub(0x71604f0, (void *)fake_notice);
    U64(HEAP) = OBJ | 1ull << 56; U64(AENT) = HEAP; U64(ATYPE) = TYPE; U64(OBJ) = TYPE;
    U64(0xebc5210) = 1ull << 60;   /* no value is in the nursery: no card to mark */

    /* two texts, one of them empty: both stored, the game told about each */
    strcpy((char *)(uintptr_t)TXT, "Now playing"); U32(TDST) = 0x20; U32(TDST + 4) = 0x28; U32(TREQ) = 1;
    run();
    CHECK(U32(TREQ) == 0 && n_str == 1 && n_empty == 1 && !strcmp(last, "Now playing"));
    CHECK(n_notice == 2 && told[0] == OBJ + 0x20 && told[1] == OBJ + 0x28 && U32(NCNT) == 2);
    CHECK(*(uint64_t *)(uintptr_t)U64(OBJ + 0x20) == RAWTY && *(uint64_t *)(uintptr_t)U64(OBJ + 0x28) == RAWTY);

    /* two values */
    n_notice = 0; U32(VDATA) = 3; U32(VDATA + 4) = 1; U32(VDATA + 8) = 7; U32(VDATA + 12) = 9; U32(VS1) = U32(VS2) = 1;
    run();
    CHECK(U32(VDONE) == 1 && n_notice == 2 && told[0] == OBJ + 8 && told[1] == OBJ + 0x18 && U64(OBJ + 8) == 7 && U64(OBJ + 0x18) == 9);

    /* the model is gone: nothing stored, nobody told */
    n_notice = 0; U64(HEAP) = 0; U32(TDST) = 0x20; U32(TDST + 4) = 0; U32(TREQ) = 1;
    run();
    CHECK(U32(TREQ) == 0 && n_notice == 0);
    printf("phone texts (cave): ok\n");
    return 0;
}
