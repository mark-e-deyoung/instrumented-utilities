cmake_minimum_required(VERSION 3.16)
project(iu-vncserver C)

set(CMAKE_C_STANDARD 11)
if(NOT DEFINED IU_LIBVNC_PREFIX)
  set(IU_LIBVNC_PREFIX "/tmp/lvnc/install")
endif()

find_package(X11 REQUIRED)
find_package(PNG QUIET)
find_package(OpenSSL REQUIRED)

add_executable(iu-vncserver iu-vncserver.c)
target_include_directories(iu-vncserver PRIVATE ${IU_LIBVNC_PREFIX}/include)
target_link_directories(iu-vncserver PRIVATE ${IU_LIBVNC_PREFIX}/lib)
# static libvncserver built from the pinned tarball (see PINS.md)
target_link_libraries(iu-vncserver PRIVATE
  vncserver
  jpeg z
  X11::X11 X11::Xext X11::Xtst
  OpenSSL::SSL OpenSSL::Crypto
  pthread dl m)
if(PNG_FOUND)
  target_compile_definitions(iu-vncserver PRIVATE HAVE_PNG=1)
  target_link_libraries(iu-vncserver PRIVATE PNG::PNG)
  message(STATUS "libpng found: snapshot format = PNG")
else()
  message(STATUS "libpng NOT found: snapshot format = PPM fallback")
endif()
