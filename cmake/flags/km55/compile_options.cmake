set(c_GLOBAL_MCU_COMPILE_DEFINES)
set(c_GLOBAL_MCU_COMPILE_ASM_OPTIONS)
set(c_GLOBAL_MCU_COMPILE_C_OPTIONS)
set(c_GLOBAL_MCU_COMPILE_CPP_OPTIONS)

# +++++++++++++++++ c_GLOBAL_MCU_COMPILE_DEFINES ++++++++++++++++ #
ameba_list_append(c_GLOBAL_MCU_COMPILE_DEFINES
    #TODO: to be removed when new cmake is ready
    MBEDTLS_CONFIG_FILE="mbedtls/config.h"
)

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

if(CONFIG_RTL8720F)
    ameba_list_append(c_GLOBAL_MCU_COMPILE_ASM_OPTIONS -march=armv8.1-m.main)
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
