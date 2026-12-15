
##########################################################################################
## * This part defines public part of the component
## * Public part will be used as global build configures for all component

set(public_includes)                #public include directories, NOTE: relative path is OK
set(public_definitions)             #public definitions
set(public_libraries)               #public libraries(files), NOTE: linked with whole-archive options

#----------------------------------------#
# Component public part, user config begin

ameba_list_append(public_libraries
    ${bt_upperstack_lib_path}/btgap.a
    ${bt_other_lib_path}/leaudio.a
    ${bt_other_lib_path}/ble_mgr.a
    ${bt_other_lib_path}/sysm.a
)

ameba_list_append_if(CONFIG_BT_DUAL_MODE public_libraries
    ${bt_other_lib_path}/bt_mgr.a
)

# Component public part, user config end
#----------------------------------------#

#WARNING: Fixed section, DO NOT change!
ameba_global_include(${public_includes})
ameba_global_define(${public_definitions})
ameba_global_library(p_NO_WHOLE_ARCHIVE ${public_libraries}) #default: whole-archived
##########################################################################################