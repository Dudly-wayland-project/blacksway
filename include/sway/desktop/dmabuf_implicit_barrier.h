#ifndef _SWAY_DESKTOP_DMABUF_IMPLICIT_BARRIER_H
#define _SWAY_DESKTOP_DMABUF_IMPLICIT_BARRIER_H

struct sway_server;

/**
 * Waits for implicit DMA-BUF write fences before applying client commits on
 * NVIDIA. The proprietary driver ignores implicit fences when sampling
 * DMA-BUFs, which can cause flicker or tearing during composition and direct
 * scan-out.
 */
void sway_dmabuf_implicit_barrier_init(struct sway_server *server);
void sway_dmabuf_implicit_barrier_fini(void);

#endif
