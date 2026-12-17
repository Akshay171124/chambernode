# Third-party notices

## FreeRTOS-Kernel

- Source: https://github.com/FreeRTOS/FreeRTOS-Kernel, tag V11.3.3, vendored as the git submodule `third_party/FreeRTOS-Kernel`.
- License: MIT (full text in `third_party/FreeRTOS-Kernel/LICENSE.md`, which carries no copyright line of its own).
- The firmware links the kernel sources `croutine.c`, `event_groups.c`, `list.c`, `queue.c`, `stream_buffer.c`, `tasks.c`, `timers.c` and the RP2040 port `portable/ThirdParty/GCC/RP2040/port.c`. No `heap_N.c` is linked.

Copyright lines, copied verbatim from the headers of those files:

- `croutine.c`, `event_groups.c`, `list.c`, `queue.c`, `stream_buffer.c`, `tasks.c`, `timers.c`:
  `Copyright (C) 2021 Amazon.com, Inc. or its affiliates. All Rights Reserved.`
- `tasks.c` (additionally):
  `Copyright 2026 Arm Limited and/or its affiliates <open-source-office@arm.com>`
- `portable/ThirdParty/GCC/RP2040/port.c`:
  `Copyright (C) 2020 Amazon.com, Inc. or its affiliates. All Rights Reserved.`
  `Copyright (c) 2021 Raspberry Pi (Trading) Ltd.`

The project's own code is under the license in `LICENSE`.
