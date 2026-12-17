# Make libuuu's gitversion.h generation cross-platform.
#
# Upstream generates the header with POSIX shell commands:
#     COMMAND mkdir -p ${generated_files_dir}
#     COMMAND sh -c '... ./gen_ver.sh ...'
# which fail on Windows ("The syntax of the command is incorrect"). The header
# only needs to define GIT_VERSION, so we drop a static one and rewrite the
# command to a portable `cmake -E copy`.
#
# On Android (ANDROID_APP=TRUE) we also apply the "platform devices" support:
# an Android app cannot enumerate /dev/bus/usb, so libuuu takes devices handed
# to it as file descriptors by android.hardware.usb.UsbManager and wraps them
# with libusb_wrap_sys_device(). See patches/libuuu/usbplatform.h. The http.cpp
# change guards the Basic-auth header behind UUUSSL (there is no OpenSSL in the
# Android build).
#
# Run as a FetchContent PATCH_COMMAND with the working directory at the
# mfgtools source root. Idempotent: re-running finds nothing to replace.

file(WRITE "libuuu/gitversion_static.h" "#define GIT_VERSION \"libuuu_1.5.243\"\n")

set(cml "libuuu/CMakeLists.txt")
file(READ "${cml}" t)

string(REPLACE
  "COMMAND mkdir -p \${generated_files_dir}"
  "COMMAND \${CMAKE_COMMAND} -E make_directory \${generated_files_dir}"
  t "${t}")

string(REPLACE
  "COMMAND sh -c 'cd \${CMAKE_CURRENT_SOURCE_DIR} && rm -f \${gitversion_h} && ./gen_ver.sh \"\${gitversion_h}.tmp\" && mv -f \"\${gitversion_h}.tmp\" \"\${gitversion_h}\"'"
  "COMMAND \${CMAKE_COMMAND} -E copy \${CMAKE_CURRENT_SOURCE_DIR}/gitversion_static.h \${gitversion_h}"
  t "${t}")

file(WRITE "${cml}" "${t}")

if(ANDROID_APP)
  set(patch_dir "${CMAKE_CURRENT_LIST_DIR}/../patches/libuuu")
  file(COPY_FILE "${patch_dir}/usbplatform.h" "libuuu/usbplatform.h")
  file(COPY_FILE "${patch_dir}/usbhotplug.cpp" "libuuu/usbhotplug.cpp")

  set(http_cpp "libuuu/http.cpp")
  file(READ "${http_cpp}" h)
  string(REPLACE
    "\t\tif (!up.first.empty())\n\t\t\trequest += \"Authorization: Basic \" + base64_encode(userpd) + \"\\r\\n\";"
    "\t\tif (!up.first.empty())\n#ifdef UUUSSL\n\t\t\trequest += \"Authorization: Basic \" + base64_encode(userpd) + \"\\r\\n\";\n#endif"
    h "${h}")
  file(WRITE "${http_cpp}" "${h}")
endif()
