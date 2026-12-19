#ifndef ZF_TEST_LINKER_DEFS_H
#define ZF_TEST_LINKER_DEFS_H

/* Native POSIX linking has no MCU RAM region; retain a bounded reservation for production snapshot tests. */
extern const char zf_test_ram[4096];
#define _image_ram_start zf_test_ram
#define _image_ram_end (zf_test_ram + sizeof(zf_test_ram))

#endif
