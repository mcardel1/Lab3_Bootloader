# USB CDC Bootloader (STM32L496)

## Relevant Links
	GitHub Repo: https://github.com/mcardel1/Lab3_Bootloader
	Youtube Walk-thought: https://youtu.be/C3Z6bz_mmSI

## Memory layout

| Region      | Start        | Size   |
|-------------|--------------|--------|
| Bootloader  | `0x08000000` | 64 KB  |
| Application | `0x08010000` | 960 KB |

Flash pages are 2 KB; the application region spans bank 1 (from page 32) and bank 2.

## How it works

1. **Boot window.** On reset the bootloader starts USB CDC and waits briefly for the host to enumerate and send a SYNC. If nothing arrives in time, it shuts USB down and jumps to the application.
2. **Sync.** The host sends `A5 A5 A5 A5`. The bootloader replies with the ACK `AC 4B`.
3. **Size.** The host sends the image size as a 4-byte little-endian value. The bootloader rejects sizes larger than `0xF0000`.
4. **Erase.** Only the flash pages needed for the image are erased (across both banks). The bootloader then sends an ACK meaning "ready".
5. **Receive.** The host sends 8-byte blocks (last block padded with `0xFF`). Each block is programmed into flash as a double word and ACKed. Nothing is buffered beyond one block.
6. **Handoff.** After the last block (or on timeout with no USB, or on a B1 press) the bootloader calls `jump_to_application()`.
7. **B1 button.** Pressing B1 raises an EXTI interrupt that only sets a flag (`application_requested`). The flag is checked in every wait loop by `check_application_request()`, so the jump happens even mid-transfer (the image may then be incomplete, by design).

### Jump sequence (`main.c`)
Validates the application's stack pointer and reset vector, locks flash, stops USB if it was started, de-inits RCC/HAL, disables SysTick, clears NVIC enables/pending, sets `VTOR` to `0x08010000`, loads the application's stack pointer, and branches to its reset handler.

## Changes outside `main.c`

### `USB_DEVICE/App/usbd_cdc_if.c` / `.h`
`CDC_Receive_FS` was extended into a small state machine (SYNC -> SIZE -> BLOCKS) and these helpers were added:

- `CDC_ResetSync()` – clears the sync shift register and receive state.
- `CDC_CheckSync()` – returns non-zero once the SYNC magic has been seen.
- `CDC_SendACK()` – transmits the 2-byte ACK (`AC 4B`) via `CDC_Transmit_FS`.
- `CDC_ACKComplete()` – returns non-zero when the previous ACK transmission has finished.
- `CDC_GetFirmwareSize(uint32_t *size)` – returns the 4-byte image size once fully received.
- `CDC_BeginFirmwareReceive(uint32_t size)` – switches the receiver to block mode for `size` bytes.
- `CDC_TakeBlock(uint8_t *dest, uint8_t *len)` – copies out a completed block (up to `BLOCK_SIZE` = 8 bytes); returns whether one was available.
- `CDC_AllowNextBlock()` – re-arms reception of the next block after the current one is programmed and ACKed.
- `CDC_ReceiveError()` – reports a receive-side error (e.g. overrun or size mismatch).

### `Core/Src/stm32l4xx_it.c` / `Core/Inc/stm32l4xx_it.h`
- `EXTI15_10_IRQHandler()` – added; forwards to `HAL_GPIO_EXTI_IRQHandler(B1_Pin)`. The HAL callback in `main.c` sets the handoff flag.

### Linker scripts
`STM32L496xx_FLASH.ld` in each project: the bootloader is limited to 64 KB at `0x08000000`; the application is linked at `0x08010000` with 960 KB.

## Host side

`Lab3_Python/Lab3_Firmware_Sender.py` implements the host half of the protocol (SYNC, size, blocks, waiting for each ACK) using the application `.bin`.
Regenerate the `.bin` after every application build (there is no post-build step):

```
arm-none-eabi-objcopy -O binary Lab3_Application.elf Lab3_Application.bin
```

Start the sender before resetting the board, since the boot window is short.
