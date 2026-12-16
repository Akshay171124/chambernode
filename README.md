# ChamberNode

ChamberNode is an RP2040 environmental-chamber node: C++17 firmware that reads a BME280 sensor over I2C and a W25Q32JV flash over SPI, and talks to a C# host tool through a COBS-framed, CRC-protected UART protocol. Firmware logic is portable and unit-tested on the host with GoogleTest.

> **Everything in this repo runs in the Wokwi simulator. No physical hardware was used.**
