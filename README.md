# Qwen4 reimagining of a Magic 8 Ball toy

Careful prompting, cajoling and browbeating got Qwen4-35B-A3B at Q_8 to succeed in making a magic 8 ball simulation in Vulkan. This is not good code, do not emulate.

Needs cmake, a build toolchain, SDL3, and Vulkan headers

```sh
# Building
cmake -S . -B build
cmake --build build --parallel

```
