set(c_GLOBAL_MCU_COMPILE_DEFINES)
set(c_GLOBAL_MCU_COMPILE_ASM_OPTIONS)
set(c_GLOBAL_MCU_COMPILE_C_OPTIONS)
set(c_GLOBAL_MCU_COMPILE_CPP_OPTIONS)

# +++++++++++++++++ c_GLOBAL_MCU_COMPILE_DEFINES ++++++++++++++++ #
ameba_list_append(c_GLOBAL_MCU_COMPILE_DEFINES
    #TODO: to be removed when new cmake is ready
    MBEDTLS_CONFIG_FILE="mbedtls/config.h"
)

# gcc also predefines __ARM_ARCH_8M_MAIN__ on Armv8.1-M, clang only predefines __ARM_ARCH_8_1M_MAIN__, but cmsis_gcc.h depends on the former
if(CONFIG_TOOLCHAIN_LLVM AND CONFIG_AMEBASMART)
    ameba_list_append(c_GLOBAL_MCU_COMPILE_DEFINES __ARM_ARCH_8M_MAIN__=1)
endif()

# 4.x: the crypto layer (tf-psa-crypto) has its own config file
if(v_MBEDTLS_VER VERSION_GREATER_EQUAL 4.0.0)
    ameba_list_append(c_GLOBAL_MCU_COMPILE_DEFINES
        TF_PSA_CRYPTO_CONFIG_FILE="psa/crypto_config_rtk.h"
    )
endif()
# +++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++ #

# +++++++++++++++ c_GLOBAL_MCU_COMPILE_ASM_OPTIONS ++++++++++++++ #
ameba_list_append(c_GLOBAL_MCU_COMPILE_ASM_OPTIONS
    -mthumb
)

if(CONFIG_AMEBAD OR CONFIG_AMEBAPRO3)
    ameba_list_append(c_GLOBAL_MCU_COMPILE_ASM_OPTIONS -march=armv8-m.main+dsp)
elseif(CONFIG_AMEBADPLUS OR CONFIG_AMEBALITE)
    ameba_list_append(c_GLOBAL_MCU_COMPILE_ASM_OPTIONS -march=armv8.1-m.main+dsp)
elseif(CONFIG_AMEBAGREEN2 OR CONFIG_RLE1509)
    ameba_list_append(c_GLOBAL_MCU_COMPILE_ASM_OPTIONS -march=armv8.1-m.main)
elseif(CONFIG_AMEBASMART)
    ameba_list_append(c_GLOBAL_MCU_COMPILE_ASM_OPTIONS -march=armv8.1-m.main+mve)
else()
    message(FATAL_ERROR "Unsupported soc type")
endif()
# +++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++ #

# ++++++++++++++++ c_GLOBAL_MCU_COMPILE_C_OPTIONS +++++++++++++++ #
ameba_list_append(c_GLOBAL_MCU_COMPILE_C_OPTIONS
    ${c_GLOBAL_MCU_COMPILE_ASM_OPTIONS}
    -mcmse
)

ameba_list_append_if(CONFIG_CPU_HAS_FPU c_GLOBAL_MCU_COMPILE_C_OPTIONS
    -mfloat-abi=hard
    -mfpu=fpv5-sp-d16
)
# +++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++ #

# +++++++++++++++ c_GLOBAL_MCU_COMPILE_CPP_OPTIONS ++++++++++++++ #
ameba_list_append(c_GLOBAL_MCU_COMPILE_CPP_OPTIONS
    ${c_GLOBAL_MCU_COMPILE_C_OPTIONS}
)
# +++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++ #
