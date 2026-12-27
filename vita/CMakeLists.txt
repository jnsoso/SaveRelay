# SaveRelay for PS Vita. Build with VitaSDK:
#   cmake -S vita -B vita/build && cmake --build vita/build      ->  vita/build/SaveRelay.vpk
cmake_minimum_required(VERSION 3.10)
if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  if(DEFINED ENV{VITASDK})
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "toolchain file")
  else()
    message(FATAL_ERROR "Please define VITASDK to point to your SDK path!")
  endif()
endif()

project(SaveRelay C)
include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)

set(VITA_APP_NAME "SaveRelay")
set(VITA_TITLEID  "SVRY00001")
set(VITA_VERSION  "01.00")

set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -O2 -Wall -Wno-format-truncation -Wno-unused-function")

# the hub client, tar and SHA-1 code are shared with the Wii U app
set(SHARED ${CMAKE_CURRENT_SOURCE_DIR}/../wiiu/source/shared)
add_executable(${PROJECT_NAME}
  source/main.c
  source/vsaves.c
  ${SHARED}/http.c
  ${SHARED}/tar.c
  ${SHARED}/sha1.c
)
target_include_directories(${PROJECT_NAME} PRIVATE source ${SHARED})
target_link_libraries(${PROJECT_NAME}
  vita2d png jpeg z m
  SceDisplay_stub SceGxm_stub SceCtrl_stub SceTouch_stub SceSysmodule_stub SceCommonDialog_stub
  SceAppUtil_stub SceAppMgr_stub SceNet_stub SceNetCtl_stub ScePower_stub ScePgf_stub SceLibKernel_stub
)

# UNSAFE: SaveRelay reads other apps' saves (ux0:pspemu, ux0:app) like any save manager
vita_create_self(eboot.bin ${PROJECT_NAME} UNSAFE)
vita_create_vpk(${PROJECT_NAME}.vpk ${VITA_TITLEID} eboot.bin
  VERSION ${VITA_VERSION}
  NAME ${VITA_APP_NAME}
  FILE sce_sys/icon0.png sce_sys/icon0.png
  FILE sce_sys/livearea/contents/bg.png sce_sys/livearea/contents/bg.png
  FILE sce_sys/livearea/contents/startup.png sce_sys/livearea/contents/startup.png
  FILE sce_sys/livearea/contents/template.xml sce_sys/livearea/contents/template.xml
)
