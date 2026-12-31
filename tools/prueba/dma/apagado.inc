// the rest that dma.c asks for and the game does not use (or the port no longer has)
uint32_t g_psx_ram_mask = 0x1FFFFF, g_psx_ram_size = 0x200000;
int g_event_step_conservative, g_psx_cyc_batch; uint32_t g_psx_cyc_batch_limit = 1u << 30; int psx_hr_gpu_hold_depth;
uint64_t psx_next_service_cycle = ~0ull;
#define NADA(n) void n(...) {}
#define CERO(n) int n(...) { return 0; }
NADA(audio_trace_event) NADA(cdrom_debug_snapshot) CERO(cdrom_dma_read) CERO(cdrom_dma_ready) CERO(cdrom_dma_sector_word_count)
CERO(cdrom_get_setloc_lba) NADA(event_ring_record_aux) NADA(gpu_set_gp0_linked_list_node) NADA(gpu_timeline_note)
NADA(gpu_ws_begin_linked_list) NADA(gpu_ws_end_linked_list) NADA(gpu_ws_native_list_begin) NADA(gpu_ws_native_list_end)
NADA(gpu_ws_native_list_node) NADA(gpu_ws_prepass_linked_list) NADA(gpu_ws_restore_linked_list_rank)
NADA(gpu_ws_validate_linked_list_header) NADA(gpu_ws_validate_linked_list_node)
NADA(mdec_debug_dma_in_end) NADA(mdec_debug_dma_in_start) NADA(mdec_debug_dma_out_end) NADA(mdec_debug_dma_out_start)
CERO(mdec_dma_read_ready) CERO(mdec_dma_read_word) CERO(mdec_dma_write_ready) NADA(mdec_dma_write_word) CERO(mdec_dma_write_words)
NADA(overlay_capture_before_dma) NADA(overlay_capture_on_dma) NADA(psx_devices_service_to_now) CERO(psx_get_in_exception)
CERO(psx_mod_gpu_dma_memory_contains) CERO(psx_mod_host_output_scope)
