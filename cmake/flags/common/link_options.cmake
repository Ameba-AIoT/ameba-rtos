set(c_GLOBAL_COMMON_LINK_OPTIONS)

# +++++++++++++++++++ c_GLOBAL_COMMON_LINK_OPTIONS +++++++++++++++++ #
ameba_list_append(c_GLOBAL_COMMON_LINK_OPTIONS
    -O2
    -nostartfiles
    # Add -Wl,--gc-sections in actual target for not rom compile.
    -Wl,--cref
    -Wl,--build-id=none
    -save-temps
    -Wl,--warn-common
)

if(CONFIG_TOOLCHAIN_PICOLIBC)
    ameba_list_append(c_GLOBAL_COMMON_LINK_OPTIONS
        "SHELL:-specs picolibc.specs"
        "SHELL:--oslib=nosys"
        -Wl,--no-warn-rwx-segments # GNU ld 2.42 (GCC 14 toolchain) warns on any RWX LOAD segment.
    )
elseif(CONFIG_TOOLCHAIN_LLVM)
    # clang has no spec file support, -lc -lnosys is added by the link rule in ameba-toolchain-asdk-llvm22.cmake
else()
    ameba_list_append(c_GLOBAL_COMMON_LINK_OPTIONS
        "SHELL:-specs nosys.specs"
    )
endif()

# if no SHELL: -Wl,-wrap,memchr and -Wl,-wrap,memcmp may be merged as -Wl,-wrap,memchr,memcmp
if(CONFIG_RLE1509)
    # The ROM contains the upstream picolibc string functions under their libc names, so they need no wrap.
    # rand stays wrapped: the ROM has no symbol named rand, and without the wrap rand() links libc's software PRNG instead of the TRNG.
    set(
        LINK_OPTIONS_ROM_WRAP
        "SHELL:-Wl,-wrap,rand"
    )
else()
    # wrap function are defined in strwrap.c
    set(
        LINK_OPTIONS_ROM_WRAP
        "SHELL:-Wl,-wrap,memchr"
        "SHELL:-Wl,-wrap,memcmp"
        "SHELL:-Wl,-wrap,memcpy"
        "SHELL:-Wl,-wrap,memmove"
        "SHELL:-Wl,-wrap,memset"
        "SHELL:-Wl,-wrap,rand"
        "SHELL:-Wl,-wrap,strcmp"
        "SHELL:-Wl,-wrap,stricmp"
        "SHELL:-Wl,-wrap,strlen"
        "SHELL:-Wl,-wrap,strtoul"
        "SHELL:-Wl,-wrap,strupr"
        "SHELL:-Wl,-wrap,strcpy"
        "SHELL:-Wl,-wrap,strncpy"
        "SHELL:-Wl,-wrap,strtol"
        # "SHELL:-Wl,-wrap,sprintf" # only allowed for ROM code
        # "SHELL:-Wl,-wrap,printf"
    )
endif()
ameba_list_append(c_GLOBAL_COMMON_LINK_OPTIONS ${LINK_OPTIONS_ROM_WRAP})

# wrap function are defined in gcc_wrap.c
ameba_list_append(c_GLOBAL_COMMON_LINK_OPTIONS
    "SHELL:-Wl,-wrap,calloc"
    "SHELL:-Wl,-wrap,free"
    "SHELL:-Wl,-wrap,malloc"
    "SHELL:-Wl,-wrap,realloc"
    "SHELL:-Wl,-wrap,_calloc_r"
    "SHELL:-Wl,-wrap,_free_r"
    "SHELL:-Wl,-wrap,_malloc_r"
    "SHELL:-Wl,-wrap,_realloc_r"
    "SHELL:-Wl,-wrap,printf"
)

# wrap function are defined in vfs_wrap.c (real implementation, or stubs when VFS is disabled in menuconfig)
ameba_list_append_if(CONFIG_VFS_SUPPORTED c_GLOBAL_COMMON_LINK_OPTIONS
    "SHELL:-Wl,-wrap,fopen"
    "SHELL:-Wl,-wrap,fclose"
    "SHELL:-Wl,-wrap,fread"
    "SHELL:-Wl,-wrap,fwrite"
    "SHELL:-Wl,-wrap,fseek"
    "SHELL:-Wl,-wrap,fsetpos"
    "SHELL:-Wl,-wrap,fgetpos"
    "SHELL:-Wl,-wrap,rewind"
    "SHELL:-Wl,-wrap,fflush"
    "SHELL:-Wl,-wrap,remove"
    "SHELL:-Wl,-wrap,rename"
    "SHELL:-Wl,-wrap,feof"
    "SHELL:-Wl,-wrap,ferror"
    "SHELL:-Wl,-wrap,ftell"
    "SHELL:-Wl,-wrap,ftruncate"
    "SHELL:-Wl,-wrap,fputc"
    "SHELL:-Wl,-wrap,fputs"
    "SHELL:-Wl,-wrap,fgets"
    "SHELL:-Wl,-wrap,stat"
    "SHELL:-Wl,-wrap,mkdir"
    "SHELL:-Wl,-wrap,scandir"
    "SHELL:-Wl,-wrap,readdir"
    "SHELL:-Wl,-wrap,opendir"
    "SHELL:-Wl,-wrap,access"
    "SHELL:-Wl,-wrap,rmdir"
    "SHELL:-Wl,-wrap,closedir"
)
# ++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++ #
