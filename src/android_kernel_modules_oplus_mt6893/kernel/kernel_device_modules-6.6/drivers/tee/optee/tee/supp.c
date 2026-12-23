// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2015, Linaro Limited
 * Copyright (c) 2024 MediaTek Inc.
 */
#include <linux/device.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/sched/signal.h>
#include <linux/atomic.h>
#include "optee_private.h"

/* 2t56: EINTR diagnostic counters (limited to avoid print flood) */
static int r_suppeintr_cnt;
static int r_suppeintr_recv_cnt;

struct optee_supp_req {
	struct list_head link;

	bool in_queue;
	u32 func;
	u32 ret;
	u32 r_oe_rid;	/* 2t57 R-OE: monotonic request id (existing 4B alignment hole) */
	size_t num_params;
	struct tee_param *param;

	struct completion c;
};
_Static_assert(offsetof(struct optee_supp_req, r_oe_rid) == 28,
	       "r_oe_rid must stay in the 4-byte alignment hole at offset 28");
_Static_assert(sizeof(struct optee_supp_req) == 80,
	       "sizeof(struct optee_supp_req) must stay 80 (kmalloc-96 class)");

/* ============ disp-port 2t57: R-OE hooks (diagnostics only, no semantic change) ============ */
extern void r_oe_rec(u32 kind, u64 id, u32 a, u32 b, u32 c);
/* kind codes (see work/optee_diag/2T57_BUILD.md) */
#define R_OE_K_THRD_ENTER	1
#define R_OE_K_ENQ_PRE		2
#define R_OE_K_NOTIFY_PRE	3
#define R_OE_K_NOTIFY_POST	4
#define R_OE_K_WAIT_ENTER	5
#define R_OE_K_WAIT_EXIT	6
#define R_OE_K_SEND_PRE		7
#define R_OE_K_SEND_POST	8
#define R_OE_K_RECV_ENTER	9
#define R_OE_K_RECV_POP		10
#define R_OE_K_RECV_WAIT_EXIT	11
#define R_OE_K_SMC_ENTER	12
#define R_OE_K_SMC_RET		13

/* Monotonic request identity stored in the existing 4-byte alignment hole of
 * struct optee_supp_req (after u32 ret, before size_t num_params): adding the
 * u32 field there keeps sizeof()/layout unchanged (static asserts below).
 * atomic_t sequence cast to u32; expected runtime has no wrap. */
static atomic_t r_oe_seq = ATOMIC_INIT(0);

void optee_supp_init(struct optee_supp *supp)
{
	memset(supp, 0, sizeof(*supp));
	mutex_init(&supp->mutex);
	init_completion(&supp->reqs_c);
	idr_init(&supp->idr);
	INIT_LIST_HEAD(&supp->reqs);
	supp->req_id = -1;
}

void optee_supp_uninit(struct optee_supp *supp)
{
	mutex_destroy(&supp->mutex);
	idr_destroy(&supp->idr);
}

void optee_supp_release(struct optee_supp *supp)
{
	int id;
	struct optee_supp_req *req;
	struct optee_supp_req *req_tmp;

	mutex_lock(&supp->mutex);

	/* Abort all request retrieved by supplicant */
	idr_for_each_entry(&supp->idr, req, id) {
		idr_remove(&supp->idr, id);
		req->ret = TEEC_ERROR_COMMUNICATION;
		complete(&req->c);
	}

	/* Abort all queued requests */
	list_for_each_entry_safe(req, req_tmp, &supp->reqs, link) {
		list_del(&req->link);
		req->in_queue = false;
		req->ret = TEEC_ERROR_COMMUNICATION;
		complete(&req->c);
	}

	supp->ctx = NULL;
	supp->req_id = -1;

	mutex_unlock(&supp->mutex);
}

/**
 * optee_supp_thrd_req() - request service from supplicant
 * @ctx:	context doing the request
 * @func:	function requested
 * @num_params:	number of elements in @param array
 * @param:	parameters for function
 *
 * Returns result of operation to be passed to secure world
 */
u32 optee_supp_thrd_req(struct tee_context *ctx, u32 func, size_t num_params,
			struct tee_param *param)

{
	struct optee *optee = tee_get_drvdata(ctx->teedev);
	struct optee_supp *supp = &optee->supp;
	struct optee_supp_req *req;
	u32 ret;
	u64 __rid = 0;

	{ extern void r_supp_rec(unsigned int func, unsigned long num);
	  r_supp_rec(func, (unsigned long)num_params); } /* R-SUPPREQ */
	{ extern void r_supevt_rec(int kind, unsigned long a, unsigned long b, unsigned long c, unsigned long d); r_supevt_rec(1, func, (unsigned long)num_params, (unsigned long)param, 0); } /* R-SUPEVT */

	/*
	 * Return in case there is no supplicant available and
	 * non-blocking request.
	 */
	if (!supp->ctx && ctx->supp_nowait)
		return TEEC_ERROR_COMMUNICATION;

	{ extern void r_supevt_rec(int kind, unsigned long a, unsigned long b, unsigned long c, unsigned long d); r_supevt_rec(5, func, (unsigned long)num_params, (unsigned long)supp->ctx, 0); } /* R-SUPEVT before kzalloc */
	req = kzalloc(sizeof(*req), GFP_KERNEL);
	if (!req)
		return TEEC_ERROR_OUT_OF_MEMORY;
	__rid = (u64)atomic_inc_return(&r_oe_seq);
	req->r_oe_rid = (u32)__rid;	/* disp-port 2t57: monotonic rid in struct hole */
	r_oe_rec(R_OE_K_THRD_ENTER, __rid, (u32)func, (u32)num_params,
		 (u32)(supp->ctx != NULL));	/* R-OE */
	{ extern void r_supevt_rec(int kind, unsigned long a, unsigned long b, unsigned long c, unsigned long d); r_supevt_rec(6, func, (unsigned long)req, 0, 0); } /* R-SUPEVT after kzalloc */

	init_completion(&req->c);
	req->func = func;
	req->num_params = num_params;
	req->param = param;
	r_oe_rec(R_OE_K_ENQ_PRE, __rid, (u32)func, (u32)num_params, 0);	/* R-OE */

	/* Insert the request in the request list */
	{ extern void r_supevt_rec(int kind, unsigned long a, unsigned long b, unsigned long c, unsigned long d); r_supevt_rec(7, func, (unsigned long)req, 0, 0); } /* R-SUPEVT before mutex_lock */
	mutex_lock(&supp->mutex);
	{ extern void r_supevt_rec(int kind, unsigned long a, unsigned long b, unsigned long c, unsigned long d); r_supevt_rec(8, func, (unsigned long)req, (unsigned long)!list_empty(&supp->reqs), supp->reqs_c.done); } /* R-SUPEVT mutex acquired */
	list_add_tail(&req->link, &supp->reqs);
	req->in_queue = true;
	mutex_unlock(&supp->mutex);
	{ extern void r_supevt_rec(int kind, unsigned long a, unsigned long b, unsigned long c, unsigned long d); r_supevt_rec(9, func, (unsigned long)req, (unsigned long)!list_empty(&supp->reqs), supp->reqs_c.done); } /* R-SUPEVT after mutex_unlock+list_add */

	/* Tell an eventual waiter there's a new request */
	{ extern void r_supevt_rec(int kind, unsigned long a, unsigned long b, unsigned long c, unsigned long d); r_supevt_rec(2, func, (unsigned long)!list_empty(&supp->reqs), supp->reqs_c.done, (unsigned long)num_params); } /* R-SUPEVT */
	r_oe_rec(R_OE_K_NOTIFY_PRE, __rid, (u32)!list_empty(&supp->reqs),
		 (u32)supp->reqs_c.done, (u32)supp->req_id);	/* R-OE before complete(reqs_c) */
	complete(&supp->reqs_c);
	r_oe_rec(R_OE_K_NOTIFY_POST, __rid, (u32)!list_empty(&supp->reqs),
		 (u32)supp->reqs_c.done, (u32)supp->req_id);	/* R-OE after complete(reqs_c) */
	{ extern void r_supevt_rec(int kind, unsigned long a, unsigned long b, unsigned long c, unsigned long d); r_supevt_rec(3, func, supp->reqs_c.done, (unsigned long)!list_empty(&supp->reqs), 0); } /* R-SUPEVT */

	/*
	 * Wait for supplicant to process and return result, once we've
	 * returned from wait_for_completion(&req->c) successfully we have
	 * exclusive access again.
	 */
	{
		int __w;
		unsigned long __t0 = jiffies;
		r_oe_rec(R_OE_K_WAIT_ENTER, __rid, (u32)func, (u32)num_params, 0);	/* R-OE */

		/* 2t56 B: signal diagnostics (limited).  Note: state may be visible
		 * only after the uninterruptible wait returns (signals are not
		 * delivered while in TASK_UNINTERRUPTIBLE). */
		if (signal_pending(current) && r_suppeintr_cnt < 32) {
			r_suppeintr_cnt++;
			pr_err("R-SUPPEINTR when=pre __w=%d pid=%d comm=%s req=%px func=%u np=%u ctx=%px sigp=%d sigpnd=%lx blocked=%lx waited_j=%lu\n",
			       -1, current->pid, current->comm, req, req->func,
			       (unsigned)req->num_params, supp->ctx,
			       (int)signal_pending(current),
			       current->pending.signal.sig[0],
			       current->blocked.sig[0], 0UL);
		}
		/* 2t56 A: uninterruptible wait - signals no longer abort/re-wait and
		 * reset the 5s timer.  Timeout still prints R-SUPPTO and returns
		 * COMMUNICATION without kfree. */
		__w = wait_for_completion_timeout(&req->c, 5 * HZ);
		r_oe_rec(R_OE_K_WAIT_EXIT, __rid, (u32)__w, (u32)req->c.done,
			 (u32)(jiffies - __t0));	/* R-OE */
		if (signal_pending(current) && r_suppeintr_cnt < 32) {
			r_suppeintr_cnt++;
			pr_err("R-SUPPEINTR when=post __w=%d pid=%d comm=%s req=%px func=%u np=%u ctx=%px sigp=%d sigpnd=%lx blocked=%lx waited_j=%lu\n",
			       __w, current->pid, current->comm, req, req->func,
			       (unsigned)req->num_params, supp->ctx,
			       (int)signal_pending(current),
			       current->pending.signal.sig[0],
			       current->blocked.sig[0], jiffies - __t0);
		}
		if (__w == 0) {
			pr_err("R-SUPPTO cpu=%d pid=%d comm=%s req=%px func=%u np=%u in_queue=%d done=%u ret=%u ctx=%px req_id=%d wait_lock=%08x waited_j=%lu list_empty=%d reqs_done=%u\n",
			       raw_smp_processor_id(), current->pid, current->comm, req,
			       req->func, (unsigned)req->num_params, (int)req->in_queue,
			       req->c.done, req->ret, supp->ctx, supp->req_id,
			       *(u32 *)&req->c.wait.lock, jiffies - __t0,
			       (int)list_empty(&supp->reqs), supp->reqs_c.done);
			return TEEC_ERROR_COMMUNICATION;
		}
		/* disp-port 2t48: only log slow waits (>= 1s) to avoid the print flood */
		if (jiffies - __t0 >= HZ)
			pr_err("R-SUPPD cpu=%d pid=%d comm=%s req=%px func=%u done=%u ret=%u waited_j=%lu\n",
			       raw_smp_processor_id(), current->pid, current->comm, req,
			       req->func, req->c.done, req->ret, jiffies - __t0);
	}

	{ extern void r_supevt_rec(int kind, unsigned long a, unsigned long b, unsigned long c, unsigned long d); r_supevt_rec(4, func, req->ret, req->c.done, (unsigned long)req->num_params); } /* R-SUPEVT */
	ret = req->ret;
	kfree(req);

	return ret;
}

static struct optee_supp_req  *supp_pop_entry(struct optee_supp *supp,
					      int num_params, int *id)
{
	struct optee_supp_req *req;

	if (supp->req_id != -1) {
		/*
		 * Supplicant should not mix synchronous and asnynchronous
		 * requests.
		 */
		return ERR_PTR(-EINVAL);
	}

	if (list_empty(&supp->reqs))
		return NULL;

	req = list_first_entry(&supp->reqs, struct optee_supp_req, link);

	if (num_params < req->num_params) {
		/* Not enough room for parameters */
		return ERR_PTR(-EINVAL);
	}

	*id = idr_alloc(&supp->idr, req, 1, 0, GFP_KERNEL);
	if (*id < 0)
		return ERR_PTR(-ENOMEM);

	list_del(&req->link);
	req->in_queue = false;

	return req;
}

static int supp_check_recv_params(size_t num_params, struct tee_param *params,
				  size_t *num_meta)
{
	size_t n;

	if (!num_params)
		return -EINVAL;

	/*
	 * If there's memrefs we need to decrease those as they where
	 * increased earlier and we'll even refuse to accept any below.
	 */
	for (n = 0; n < num_params; n++)
		if (tee_param_is_memref(params + n) && params[n].u.memref.shm)
			tee_shm_put(params[n].u.memref.shm);

	/*
	 * We only expect parameters as TEE_IOCTL_PARAM_ATTR_TYPE_NONE with
	 * or without the TEE_IOCTL_PARAM_ATTR_META bit set.
	 */
	for (n = 0; n < num_params; n++)
		if (params[n].attr &&
		    params[n].attr != TEE_IOCTL_PARAM_ATTR_META)
			return -EINVAL;

	/* At most we'll need one meta parameter so no need to check for more */
	if (params->attr == TEE_IOCTL_PARAM_ATTR_META)
		*num_meta = 1;
	else
		*num_meta = 0;

	return 0;
}

/**
 * optee_supp_recv() - receive request for supplicant
 * @ctx:	context receiving the request
 * @func:	requested function in supplicant
 * @num_params:	number of elements allocated in @param, updated with number
 *		used elements
 * @param:	space for parameters for @func
 *
 * Returns 0 on success or <0 on failure
 */
int optee_supp_recv(struct tee_context *ctx, u32 *func, u32 *num_params,
		    struct tee_param *param)
{
	struct tee_device *teedev = ctx->teedev;
	struct optee *optee = tee_get_drvdata(teedev);
	struct optee_supp *supp = &optee->supp;
	struct optee_supp_req *req = NULL;
	int id;
	size_t num_meta;
	int rc;

	rc = supp_check_recv_params(*num_params, param, &num_meta);
	if (rc)
		return rc;

	while (true) {
	r_oe_rec(R_OE_K_RECV_ENTER, 0, (u32)!list_empty(&supp->reqs),
		 (u32)supp->req_id, (u32)supp->reqs_c.done);	/* R-OE */
	{ extern void r_supevt_rec(int kind, unsigned long a, unsigned long b, unsigned long c, unsigned long d); r_supevt_rec(10, *num_params, (unsigned long)!list_empty(&supp->reqs), (unsigned long)supp->req_id, 0); } /* R-SUPEVT */
		mutex_lock(&supp->mutex);
		req = supp_pop_entry(supp, *num_params - num_meta, &id);
		mutex_unlock(&supp->mutex);
	{ extern void r_supevt_rec(int kind, unsigned long a, unsigned long b, unsigned long c, unsigned long d); { unsigned long __r = (unsigned long)req; if (IS_ERR(req)) __r = (unsigned long)PTR_ERR(req);
		  r_supevt_rec(11, __r, (unsigned long)id, (unsigned long)supp->req_id, (unsigned long)!list_empty(&supp->reqs)); } } /* R-SUPEVT */

		if (req) {
			if (IS_ERR(req))
				return PTR_ERR(req);
			r_oe_rec(R_OE_K_RECV_POP, (u64)req->r_oe_rid, (u32)req->func,
				 (u32)id, (u32)supp->req_id);	/* R-OE pop ok */
			break;
		}

		/*
		 * If we didn't get a request we'll block in
		 * wait_for_completion() to avoid needless spinning.
		 *
		 * This is where supplicant will be hanging most of
		 * the time, let's make this interruptable so we
		 * can easily restart supplicant if needed.
		 */
		{ int __w = wait_for_completion_interruptible(&supp->reqs_c);
	{ extern void r_supevt_rec(int kind, unsigned long a, unsigned long b, unsigned long c, unsigned long d); r_supevt_rec(13, (unsigned long)__w, (unsigned long)!list_empty(&supp->reqs), supp->reqs_c.done, 0); } /* R-SUPEVT */
		  r_oe_rec(R_OE_K_RECV_WAIT_EXIT, 0, (u32)__w, (u32)supp->reqs_c.done,
			   (u32)!list_empty(&supp->reqs));	/* R-OE */
		  if (__w < 0 && r_suppeintr_recv_cnt < 32) {
			r_suppeintr_recv_cnt++;
			pr_err("R-SUPPEINTR-RECV __w=%d pid=%d comm=%s req_id=%d reqs_done=%u list_empty=%d sigp=%d sigpnd=%lx blocked=%lx\n",
			       __w, current->pid, current->comm, supp->req_id,
			       supp->reqs_c.done, (int)list_empty(&supp->reqs),
			       (int)signal_pending(current),
			       current->pending.signal.sig[0], current->blocked.sig[0]);
		  }
		  if (__w) return -ERESTARTSYS; }
	}

	if (num_meta) {
		/*
		 * tee-supplicant support meta parameters -> requsts can be
		 * processed asynchronously.
		 */
		param->attr = TEE_IOCTL_PARAM_ATTR_TYPE_VALUE_INOUT |
			      TEE_IOCTL_PARAM_ATTR_META;
		param->u.value.a = id;
		param->u.value.b = 0;
		param->u.value.c = 0;
	} else {
		mutex_lock(&supp->mutex);
		supp->req_id = id;
		mutex_unlock(&supp->mutex);
	}

	*func = req->func;
	*num_params = req->num_params + num_meta;
	memcpy(param + num_meta, req->param,
	       sizeof(struct tee_param) * req->num_params);
	{ extern void r_supevt_rec(int kind, unsigned long a, unsigned long b, unsigned long c, unsigned long d); r_supevt_rec(12, req->func, req->num_params, (unsigned long)id, (unsigned long)supp->req_id); } /* R-SUPEVT */

	return 0;
}

static struct optee_supp_req *supp_pop_req(struct optee_supp *supp,
					   size_t num_params,
					   struct tee_param *param,
					   size_t *num_meta)
{
	struct optee_supp_req *req;
	int id;
	size_t nm;
	const u32 attr = TEE_IOCTL_PARAM_ATTR_TYPE_VALUE_INOUT |
			 TEE_IOCTL_PARAM_ATTR_META;

	if (!num_params)
		return ERR_PTR(-EINVAL);

	if (supp->req_id == -1) {
		if (param->attr != attr)
			return ERR_PTR(-EINVAL);
		id = param->u.value.a;
		nm = 1;
	} else {
		id = supp->req_id;
		nm = 0;
	}

	req = idr_find(&supp->idr, id);
	if (!req)
		return ERR_PTR(-ENOENT);

	if ((num_params - nm) != req->num_params)
		return ERR_PTR(-EINVAL);

	idr_remove(&supp->idr, id);
	supp->req_id = -1;
	*num_meta = nm;

	return req;
}

/**
 * optee_supp_send() - send result of request from supplicant
 * @ctx:	context sending result
 * @ret:	return value of request
 * @num_params:	number of parameters returned
 * @param:	returned parameters
 *
 * Returns 0 on success or <0 on failure.
 */
int optee_supp_send(struct tee_context *ctx, u32 ret, u32 num_params,
		    struct tee_param *param)
{
	struct tee_device *teedev = ctx->teedev;
	struct optee *optee = tee_get_drvdata(teedev);
	struct optee_supp *supp = &optee->supp;
	struct optee_supp_req *req;
	size_t n;
	size_t num_meta;
	u64 __srid = 0;	/* disp-port 2t57 R-OE */
	u32 __sret = 0;

	mutex_lock(&supp->mutex);
	req = supp_pop_req(supp, num_params, param, &num_meta);
	mutex_unlock(&supp->mutex);

	if (IS_ERR(req)) {
		/* Something is wrong, let supplicant restart. */
		return PTR_ERR(req);
	}
	{ extern void r_supevt_rec(int kind, unsigned long a, unsigned long b, unsigned long c, unsigned long d); { unsigned long __p0 = 0; if (num_params) __p0 = param[0].u.value.a;
		  r_supevt_rec(20, req->func, ret, (unsigned long)num_params, __p0); } } /* R-SUPEVT */

	/* Update out and in/out parameters */
	for (n = 0; n < req->num_params; n++) {
		struct tee_param *p = req->param + n;

		switch (p->attr & TEE_IOCTL_PARAM_ATTR_TYPE_MASK) {
		case TEE_IOCTL_PARAM_ATTR_TYPE_VALUE_OUTPUT:
		case TEE_IOCTL_PARAM_ATTR_TYPE_VALUE_INOUT:
			p->u.value.a = param[n + num_meta].u.value.a;
			p->u.value.b = param[n + num_meta].u.value.b;
			p->u.value.c = param[n + num_meta].u.value.c;
			break;
		case TEE_IOCTL_PARAM_ATTR_TYPE_MEMREF_OUTPUT:
		case TEE_IOCTL_PARAM_ATTR_TYPE_MEMREF_INOUT:
			p->u.memref.size = param[n + num_meta].u.memref.size;
			break;
		default:
			break;
		}
	}
	req->ret = ret;
	__srid = (u64)req->r_oe_rid;
	__sret = ret;
	r_oe_rec(R_OE_K_SEND_PRE, __srid, __sret, (u32)req->c.done,
		 (u32)(req->in_queue ? 1 : 0));	/* R-OE pre-complete (scalars only) */

	/* Let the requesting thread continue.
	 * R-SUPPUAF: r_supevt_rec(22) used to run AFTER complete(&req->c); the
	 * waiter may kfree(req) immediately -> UAF read.  Record it BEFORE complete
	 * and never touch req after complete.
	 */
	{ extern void r_supevt_rec(int kind, unsigned long a, unsigned long b, unsigned long c, unsigned long d); r_supevt_rec(21, req->func, ret, (unsigned long)req->num_params, req->c.done); } /* R-SUPEVT */
	{ extern void r_supevt_rec(int kind, unsigned long a, unsigned long b, unsigned long c, unsigned long d); unsigned int __done = req->c.done; r_supevt_rec(22, req->func, ret, __done, 0); } /* R-SUPEVT */
	complete(&req->c);
	r_oe_rec(R_OE_K_SEND_POST, __srid, __sret, 0, 0);	/* R-OE post-complete (scalars only, no req deref) */

	return 0;
}
