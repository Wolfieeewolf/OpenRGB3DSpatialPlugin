# The copy users get has no log code in it. For a dev copy that logs to %TEMP%:
#   cmake ... -DGW_DEV_LOG=ON     or     build_shims.ps1 -Dev
option(GW_DEV_LOG "Dev copy: write a capture log to %TEMP%" OFF)
if(GW_DEV_LOG)
    add_compile_definitions(GW_DEV_LOG)
endif()
