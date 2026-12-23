/* SPDX-License-Identifier: GPL-2.0 */
/*
 * R-DMA32F: ZONE_DMA32-safe page allocator for the MediaTek system heap.
 *
 * Why this file exists
 * --------------------
 * This vendor 6.6 kernel has an out-of-tree "virtual zone" patch in
 * __gfp_zone() (include/linux/gfp.h):
 *
 *	if ((flags & __GFP_COMP) &&
 *	    (!static_branch_unlikely(&movablecore_enabled) ||
 *	     (flags & __GFP_MOVABLE)))
 *		return LAST_VIRT_ZONE;		// = ZONE_NOMERGE
 *
 * On the ares boot ("movablecore=" absent, no virtual zones populated) that
 * makes highest_zoneidx == LAST_VIRT_ZONE, so the allocator starts its
 * zonelist walk at ZONE_NORMAL and silently ignores __GFP_DMA32.  Every
 * system_heap page pool request carries __GFP_COMP (order_flags[] and
 * mtk_dmabuf_page_pool_create()), so "DMA32" allocations still came back
 * from ZONE_NORMAL at >4GB and dma_map_sgtable() on the 32-bit-mask
 * dispsys_config device overflowed (-ENOMEM).
 *
 * Fix: pass the gfp mask *without* __GFP_COMP to alloc_pages() so
 * __gfp_zone() does a normal table lookup and honours __GFP_DMA32, then
 * rebuild exactly the compound-page metadata that prep_compound_page()
 * (mm/page_alloc.c, not exported) would have installed.  The resulting
 * pages are ordinary compound pages from ZONE_DMA32: compound_order(),
 * page_size(), PageHead() and the normal __free_pages() path all behave as
 * before.
 */
#ifndef _MTK_DMA32_ALLOC_H
#define _MTK_DMA32_ALLOC_H

#include <linux/atomic.h>
#include <linux/gfp.h>
#include <linux/mm.h>
#include <linux/mm_types.h>
#include <linux/page-flags.h>
#include <linux/poison.h>

/* Mirror of prep_compound_page()/prep_compound_head()/prep_compound_tail(). */
static inline void mtk_dma32_prep_compound(struct page *page, unsigned int order)
{
	struct folio *folio = (struct folio *)page;
	int i, nr_pages = 1 << order;

	__SetPageHead(page);
	for (i = 1; i < nr_pages; i++) {
		struct page *p = page + i;

		p->mapping = TAIL_MAPPING;
		set_compound_head(p, page);
		set_page_private(p, 0);
	}

	/* folio_set_order() + the three atomics from prep_compound_head() */
	folio->_flags_1 = (folio->_flags_1 & ~0xffUL) | order;
#ifdef CONFIG_64BIT
	folio->_folio_nr_pages = 1U << order;
#endif
	atomic_set(&folio->_entire_mapcount, -1);
	atomic_set(&folio->_nr_pages_mapped, 0);
	atomic_set(&folio->_pincount, 0);
}

/*
 * Allocate 2^order pages from ZONE_DMA32 (when gfp carries __GFP_DMA32) and
 * return them as a compound page.  __GFP_COMP is removed only for the
 * allocator call; the compound layout is established afterwards.
 */
static inline struct page *mtk_dma32_alloc_pages(gfp_t gfp, unsigned int order)
{
	gfp_t g = gfp & ~__GFP_COMP;
	struct page *page;
	unsigned long long end;

	page = alloc_pages(g, order);
	if (!page)
		return NULL;

	if (order)
		mtk_dma32_prep_compound(page, order);

	end = (unsigned long long)page_to_phys(page) +
	      ((unsigned long long)PAGE_SIZE << order);
	if (unlikely(end > 0x100000000ULL)) {
		/* Bounded sanity check: must stay silent after the fix. */
		static atomic_t r_dma32_high = ATOMIC_INIT(0);

		if (atomic_inc_return(&r_dma32_high) <= 8)
			pr_warn("R-DMA32F: HIGH page phys=0x%llx order=%u gfp=0x%x\n",
				(unsigned long long)page_to_phys(page), order, gfp);
	}

	return page;
}

#endif /* _MTK_DMA32_ALLOC_H */
