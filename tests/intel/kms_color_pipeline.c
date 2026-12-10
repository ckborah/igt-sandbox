// SPDX-License-Identifier: MIT
/*
 * Copyright © 2026 Intel Corporation
 */

/**
 * TEST: kms color pipeline
 * Category: Display
 * Description: Test to validate DRM colorops at plane level
 * Driver requirement: i915, xe
 * Mega feature: Color Management
 */

#include "kms_color_helper.h"
#include "kms_colorop_helper.h"

#define MAX_COLOROPS	5

/**
 * SUBTEST: plane-%s
 * Description: Test plane color pipeline with colorops: %arg[1].
 *
 * arg[1]:
 *
 * @lut1d:			1D LUT
 * @lut1d-pre-ctm3x4:		1D LUT PRE CTM 3x4
 * @lut1d-post-ctm3x4:		1D LUT POST CTM 3x4
 * @ctm3x4:			3X4 CTM
 * @lut1d-ctm3x4:		1D LUT --> 3X4 CTM
 * @ctm3x4-lut1d:		3X4 CTM --> 1D LUT
 * @lut1d-lut1d:		1D LUT --> 1D LUT
 * @lut1d-ctm3x4-lut1d:		1D LUT --> 3X4 CTM --> 1D LUT
 * @lut3d-green-only:		3D LUT
 * @ctm3x3-identity:		3X3 CTM identity
 * @ctm3x3-red-to-blue:		3X3 CTM adding red into blue
 * @ctm3x3-green-to-red:	3X3 CTM adding green into red
 * @ctm3x3-blue-to-red:		3X3 CTM adding blue into red
 * @ctm3x3-zero:		3X3 CTM zeroing all channels
 * @ctm3x3-0-25:		3X3 CTM scaling all channels by 0.25
 * @ctm3x3-0-50:		3X3 CTM scaling all channels by 0.5
 * @ctm3x3-0-75:		3X3 CTM scaling all channels by 0.75
 * @ctm3x3-double:		3X3 CTM doubling all channels (clamps)
 * @ctm3x3-negative:		3X3 CTM negating all channels
 * @ctm3x3-signed:		3X3 CTM with negative and positive coefficients mixing channels
 * @multiplier-zero:		Multiplier 0.0
 * @multiplier-0-25:		Multiplier 0.25
 * @multiplier-0-50:		Multiplier 0.5
 * @multiplier-0-75:		Multiplier 0.75
 * @ctm3x3-multiplier:		3X3 CTM 0.5 --> Multiplier 0.5
 * @ctm3x3-double-multiplier-0-50:	3X3 CTM 2.0 --> Multiplier 0.5, values above 1.0 are not clamped in between
 */

IGT_TEST_DESCRIPTION("Test DRM colorops at plane level");

static void test_cleanup(data_t *data)
{
	if (data->pipe_crc) {
		igt_pipe_crc_free(data->pipe_crc);
		data->pipe_crc = NULL;
	}

	igt_output_set_crtc(data->output, NULL);
	igt_display_commit_atomic(&data->display, DRM_MODE_ATOMIC_ALLOW_MODESET, NULL);
}

static void test_setup(data_t *data, igt_crtc_t *crtc)
{
	igt_require_pipe_crc(data->drm_fd);
	igt_require(crtc);
	igt_require(crtc->n_planes > 0);

	igt_output_set_crtc(data->output, crtc);

	data->primary = igt_crtc_get_plane_type(crtc, DRM_PLANE_TYPE_PRIMARY);
	data->mode = igt_output_get_mode(data->output);
	igt_require(data->mode);

	data->pipe_crc = igt_crtc_crc_new(crtc,
					  IGT_PIPE_CRC_SOURCE_AUTO);

	/* Disable Pipe color props. */
	disable_ctm(crtc);
	disable_degamma(crtc);
	disable_gamma(crtc);

	igt_display_commit_atomic(&data->display, DRM_MODE_ATOMIC_ALLOW_MODESET, NULL);
}

static bool linear_colorops_only(kms_colorop_t *colorops[])
{
	int i;

	if (!colorops[0])
		return false;

	for (i = 0; colorops[i]; i++) {
		if (colorops[i]->type != KMS_COLOROP_CTM_3X4 &&
		    colorops[i]->type != KMS_COLOROP_CTM_3X3 &&
		    colorops[i]->type != KMS_COLOROP_MULTIPLIER)
			return false;
	}

	return true;
}

/*
 * A cursor plane is smaller than the mode, so it needs a primary plane
 * underneath. A cursor_size of 0 means the plane covers the whole mode.
 */
static void set_fb_size(drmModeModeInfo *mode, int cursor_size,
			drmModeModeInfo *fb_mode /* out */)
{
	*fb_mode = *mode;

	if (cursor_size) {
		fb_mode->hdisplay = cursor_size;
		fb_mode->vdisplay = cursor_size;
	}
}

/* Multiples of 4 keep the 0.25, 0.5 and 0.75 scalings exact in 8 bits */
static const color_t colors_mult4[] = {
	{ 200 / 255.0, 100 / 255.0,  48 / 255.0 },
	{  60 / 255.0, 180 / 255.0, 240 / 255.0 },
	{ 252 / 255.0,   0 / 255.0, 128 / 255.0 },
};

/* The same colors in another order, for a second cursor image */
static const color_t colors_mult4_alt[] = {
	{ 252 / 255.0,   0 / 255.0, 128 / 255.0 },
	{ 200 / 255.0, 100 / 255.0,  48 / 255.0 },
	{  60 / 255.0, 180 / 255.0, 240 / 255.0 },
};

#define CURSOR_POS_X	100
#define CURSOR_POS_Y	100

static void show_cursor_background(data_t *data, igt_plane_t *cursor,
				   int x, int y, struct igt_fb *bg_fb /* out */)
{
	igt_assert(igt_create_color_fb(data->drm_fd, data->mode->hdisplay,
				       data->mode->vdisplay,
				       DRM_FORMAT_XRGB8888, DRM_FORMAT_MOD_LINEAR,
				       0.1, 0.1, 0.1, bg_fb));
	igt_plane_set_fb(data->primary, bg_fb);
	igt_plane_set_position(cursor, x, y);
}

static void hide_cursor_background(data_t *data, struct igt_fb *bg_fb)
{
	igt_plane_set_fb(data->primary, NULL);
	igt_display_commit_atomic(&data->display, 0, NULL);
	igt_remove_fb(data->drm_fd, bg_fb);
}

/* With --report-only a CRC mismatch is reported but does not fail the test */
static bool report_only;

static void check_crc_equal(const igt_crc_t *crc_ref, const igt_crc_t *crc_pipe)
{
	if (report_only && !igt_check_crc_equal(crc_ref, crc_pipe))
		igt_warn("CRC MISMATCH (report only, not failing)\n");
	else
		igt_assert_crc_equal(crc_ref, crc_pipe);
}

static void
capture_ref_crc(data_t *data, igt_output_t *output,
		const color_t *fb_color, int cursor_size, int x, int y,
		igt_crc_t *crc /* out */)
{
	struct igt_fb fb, bg_fb;
	drmModeModeInfo *mode, fb_mode;
	igt_plane_t *primary, *plane;
	char *crc_str;
	int ret;

	/*
	 * Since CRC is collected at Pipe level,
	 * collecting crc for primary plane
	 * is enough for reference. A cursor reference needs the cursor itself.
	 */
	primary = igt_output_get_plane(output, DRM_PLANE_TYPE_PRIMARY);
	plane = cursor_size ? igt_output_get_plane(output, DRM_PLANE_TYPE_CURSOR) :
			      primary;

	mode = igt_output_get_mode(output);
	set_fb_size(mode, cursor_size, &fb_mode);
	igt_assert_fd(igt_create_fb(data->drm_fd,
				    fb_mode.hdisplay, fb_mode.vdisplay,
				    DRM_FORMAT_XRGB8888,
				    DRM_FORMAT_MOD_LINEAR,
				    &fb));

	if (cursor_size)
		show_cursor_background(data, plane, x, y, &bg_fb);

	paint_rectangles(data, &fb_mode, fb_color, &fb);
	igt_plane_set_fb(plane, &fb);
	ret = igt_display_try_commit_atomic(&data->display, 0, NULL);
	igt_assert(!ret);

	igt_wait_for_vblank(primary->crtc);
	igt_pipe_crc_collect_crc(data->pipe_crc, crc);

	igt_plane_set_fb(plane, NULL);
	if (cursor_size)
		hide_cursor_background(data, &bg_fb);
	else
		igt_display_commit_atomic(&data->display, 0, NULL);

	igt_remove_fb(data->drm_fd, &fb);

	crc_str = igt_crc_to_string(crc);
	igt_debug("CRC for reference fb: %s\n", crc_str);
	free(crc_str);
}

static void _test_plane_colorops(data_t *data,
				 igt_plane_t *plane,
				 const color_t *fb_colors,
				 igt_crc_t *crc_ref,
				 kms_colorop_t *colorops[],
				 uint32_t input_format,
				 int cursor_size)
{
	igt_display_t *display = &data->display;
	drmModeModeInfo mode;
	igt_colorop_t *color_pipeline;
	igt_crc_t crc_pipe;
	struct igt_fb fb, bg_fb;
	bool is_yuv = igt_format_is_yuv(input_format);

	color_pipeline = get_color_pipeline(display, plane, colorops);
	igt_skip_on(!color_pipeline);

	set_fb_size(data->mode, cursor_size, &mode);

	if (is_yuv) {
		enum igt_color_encoding encoding;
		enum igt_color_range range;

		igt_assert(colorops[0]);
		igt_assert_eq(colorops[0]->type, KMS_COLOROP_FIXED_MATRIX);
		encoding = colorops[0]->fixed_matrix_info.encoding;
		range = colorops[0]->fixed_matrix_info.range;

		igt_assert(igt_create_fb_with_bo_size(data->drm_fd,
						      mode.hdisplay,
						      mode.vdisplay,
						      input_format,
						      DRM_FORMAT_MOD_LINEAR,
						      encoding, range,
						      &fb, 0, 0));
	} else {
		igt_assert(igt_create_fb(data->drm_fd,
					 mode.hdisplay,
					 mode.vdisplay,
					 input_format,
					 DRM_FORMAT_MOD_LINEAR,
					 &fb));
	}

	if (cursor_size)
		show_cursor_background(data, plane, CURSOR_POS_X, CURSOR_POS_Y, &bg_fb);

	set_color_pipeline(display, plane, colorops, color_pipeline);

	if (linear_colorops_only(colorops) || is_yuv)
		paint_rectangles(data, &mode, fb_colors, &fb);
	else
		paint_gradient_rectangles(data, &mode, fb_colors, &fb);

	igt_plane_set_fb(plane, &fb);
	igt_display_commit_atomic(&data->display, 0, NULL);
	igt_wait_for_vblank(plane->crtc);
	igt_pipe_crc_collect_crc(data->pipe_crc, &crc_pipe);

	/* Cleanup before assert so failed plane doesn't affect next plane */
	igt_plane_set_color_pipeline(plane, NULL);
	reset_colorops(colorops);
	igt_plane_set_fb(plane, NULL);
	if (cursor_size)
		hide_cursor_background(data, &bg_fb);
	else
		igt_display_commit_atomic(&data->display, 0, NULL);
	igt_remove_fb(data->drm_fd, &fb);

	/*
	 * YUV conversion can produce CRC mismatches due to rounding errors.
	 * Driver state validates this flow; kms_chamelium_color_pipeline covers
	 * frame-capture comparison with tolerance for small differences between
	 * the software color model and the hardware fixed-point matrix.
	 */
	if (!is_yuv)
		check_crc_equal(crc_ref, &crc_pipe);
}

/*
 * Cursor planes are smaller than the mode and need their own reference CRC
 * for each size. Skip cursors that don't expose the pipeline asked for.
 */
static void test_colorops_on_cursor(data_t *data, igt_crtc_t *crtc,
				    igt_plane_t *plane, unsigned int plane_id,
				    const color_t *fb_colors,
				    const color_t *exp_colors,
				    kms_colorop_t *colorops[])
{
	static const int sizes[] = { 64, 128, 256 };
	uint64_t max_size = 0;

	if (!exp_colors || !get_color_pipeline(&data->display, plane, colorops))
		return;

	igt_assert_eq(drmGetCap(data->drm_fd, DRM_CAP_CURSOR_WIDTH, &max_size), 0);

	for (int i = 0; i < ARRAY_SIZE(sizes); i++) {
		igt_crc_t ref_crc;

		if (sizes[i] > max_size)
			break;

		igt_dynamic_f("pipe-%s-plane-%u-%d", igt_crtc_name(crtc),
			      plane_id, sizes[i]) {
			capture_ref_crc(data, data->output, exp_colors, sizes[i],
					CURSOR_POS_X, CURSOR_POS_Y, &ref_crc);
			_test_plane_colorops(data, plane, fb_colors, &ref_crc,
					     colorops, DRM_FORMAT_ARGB8888,
					     sizes[i]);
		}
	}
}

static void test_colorops_on_planes(data_t *data, igt_crtc_t *crtc,
				    const color_t *fb_colors,
				    const color_t *exp_colors, igt_crc_t *ref_crc,
				    kms_colorop_t *colorops[], uint32_t input_format)
{
	int n_planes = crtc->n_planes;
	int first_plane = -1, last_plane = -1;
	bool in_simulation = igt_run_in_simulation();
	igt_output_t *output = data->output;
	igt_plane_t *plane;

	for (int plane_id = 0; plane_id < n_planes; plane_id++) {
		plane = igt_output_get_plane(output, plane_id);

		if (!igt_plane_has_prop(plane, IGT_PLANE_COLOR_PIPELINE))
			continue;

		if (first_plane < 0)
			first_plane = plane_id;

		last_plane = plane_id;
	}

	for (int plane_id = 0; plane_id < n_planes; plane_id++) {
		plane = igt_output_get_plane(output, plane_id);

		if (!igt_plane_has_prop(plane, IGT_PLANE_COLOR_PIPELINE))
			continue;

		if (in_simulation &&
		    plane_id != first_plane && plane_id != last_plane)
			continue;

		if (plane->type == DRM_PLANE_TYPE_CURSOR) {
			test_colorops_on_cursor(data, crtc, plane, plane_id,
						fb_colors, exp_colors, colorops);
			continue;
		}

		igt_dynamic_f("pipe-%s-plane-%u", igt_crtc_name(crtc), plane_id)
			_test_plane_colorops(data, plane, fb_colors,
					     ref_crc, colorops, input_format, 0);
	}
}

/* Expected colors: the colorops applied in software, as 8 bit values. */
static void transform_colors(const color_t *in, kms_colorop_t *colorops[],
			     color_t *out /* out, 3 colors */)
{
	for (int i = 0; i < 3; i++) {
		igt_pixel_t pixel = { in[i].r, in[i].g, in[i].b };
		double c[3];

		for (int j = 0; colorops[j]; j++)
			colorops[j]->transform(&pixel);

		c[0] = pixel.r;
		c[1] = pixel.g;
		c[2] = pixel.b;
		for (int k = 0; k < 3; k++)
			c[k] = floor(min(max(c[k], 0.0), 1.0) * 255.0 + 0.5) / 255.0;

		out[i] = (color_t){ c[0], c[1], c[2] };
	}
}

static void test_plane_colorops(data_t *data, igt_crtc_t *crtc,
				const color_t *fb_colors,
				const color_t *exp_colors,
				kms_colorop_t *colorops[])
{
	color_t transformed[3];
	igt_crc_t ref_crc;

	/* Without expected colors, apply the colorops in software */
	if (!exp_colors) {
		transform_colors(fb_colors, colorops, transformed);
		exp_colors = transformed;
	}

	capture_ref_crc(data, data->output, exp_colors, 0, 0, 0, &ref_crc);
	test_colorops_on_planes(data, crtc, fb_colors, exp_colors, &ref_crc,
				colorops, DRM_FORMAT_XRGB8888);
}

/*
 * The multiplier's MULTIPLIER property is a range. Both ends must be accepted
 * and a value just outside of it must be rejected, checked without committing.
 */
static void _test_multiplier_range(data_t *data, igt_plane_t *plane,
				   int cursor_size)
{
	kms_colorop_t *colorops[] = { &kms_colorop_multiply_0_50, NULL };
	igt_display_t *display = &data->display;
	igt_colorop_t *color_pipeline, *colorop;
	struct igt_fb fb, bg_fb;
	drmModePropertyPtr prop;
	drmModeModeInfo mode;
	uint64_t min, max;

	color_pipeline = get_color_pipeline(display, plane, colorops);
	igt_skip_on(!color_pipeline);

	colorop = kms_colorop_multiply_0_50.colorop;
	prop = drmModeGetProperty(data->drm_fd, colorop->props[IGT_COLOROP_MULTIPLIER]);
	igt_assert(prop && (prop->flags & DRM_MODE_PROP_RANGE));
	min = prop->values[0];
	max = prop->values[1];
	drmModeFreeProperty(prop);
	igt_require_f(min > 0 || max < UINT64_MAX,
		      "The multiplier range has nothing outside of it\n");

	set_fb_size(data->mode, cursor_size, &mode);
	igt_assert(igt_create_fb(data->drm_fd, mode.hdisplay, mode.vdisplay,
				 cursor_size ? DRM_FORMAT_ARGB8888 : DRM_FORMAT_XRGB8888,
				 DRM_FORMAT_MOD_LINEAR, &fb));
	if (cursor_size)
		show_cursor_background(data, plane, CURSOR_POS_X, CURSOR_POS_Y, &bg_fb);
	igt_plane_set_fb(plane, &fb);
	set_color_pipeline(display, plane, colorops, color_pipeline);

	igt_colorop_set_prop_value(colorop, IGT_COLOROP_MULTIPLIER, min);
	igt_assert_eq(igt_display_try_commit_atomic(display, DRM_MODE_ATOMIC_TEST_ONLY, NULL), 0);

	igt_colorop_set_prop_value(colorop, IGT_COLOROP_MULTIPLIER, max);
	igt_assert_eq(igt_display_try_commit_atomic(display, DRM_MODE_ATOMIC_TEST_ONLY, NULL), 0);

	if (max < UINT64_MAX) {
		igt_colorop_set_prop_value(colorop, IGT_COLOROP_MULTIPLIER, max + 1);
		igt_assert_lt(igt_display_try_commit_atomic(display, DRM_MODE_ATOMIC_TEST_ONLY, NULL), 0);
	}

	if (min > 0) {
		igt_colorop_set_prop_value(colorop, IGT_COLOROP_MULTIPLIER, min - 1);
		igt_assert_lt(igt_display_try_commit_atomic(display, DRM_MODE_ATOMIC_TEST_ONLY, NULL), 0);
	}

	igt_plane_set_color_pipeline(plane, NULL);
	reset_colorops(colorops);
	igt_plane_set_fb(plane, NULL);
	if (cursor_size)
		hide_cursor_background(data, &bg_fb);
	else
		igt_display_commit_atomic(display, 0, NULL);
	igt_remove_fb(data->drm_fd, &fb);
}

static void test_multiplier_range(data_t *data, igt_crtc_t *crtc)
{
	for (int plane_id = 0; plane_id < crtc->n_planes; plane_id++) {
		igt_plane_t *plane = igt_output_get_plane(data->output, plane_id);
		kms_colorop_t *colorops[] = { &kms_colorop_multiply_0_50, NULL };
		int cursor_size = plane->type == DRM_PLANE_TYPE_CURSOR ? 64 : 0;

		if (!igt_plane_has_prop(plane, IGT_PLANE_COLOR_PIPELINE) ||
		    !get_color_pipeline(&data->display, plane, colorops))
			continue;

		igt_dynamic_f("pipe-%s-plane-%u", igt_crtc_name(crtc), plane_id)
			_test_multiplier_range(data, plane, cursor_size);
	}
}

/*
 * Legacy cursor ioctls with a cursor color pipeline in different states. The
 * pipeline is a 0.5 matrix followed by a 0.5 multiplier. The legacy ioctls
 * must neither change nor lose the colors, and must keep working as before
 * when no pipeline is set or after it was cleared.
 */
enum legacy_state {
	LEGACY_NONE,		/* no pipeline selected */
	LEGACY_SET,		/* pipeline selected */
	LEGACY_DESELECTED,	/* pipeline selected, then cleared */
	LEGACY_NUM_STATES
};

static const char * const legacy_state_names[LEGACY_NUM_STATES] = {
	[LEGACY_NONE] = "none",
	[LEGACY_SET] = "set",
	[LEGACY_DESELECTED] = "deselected",
};

#define LEGACY_POS2_X	300
#define LEGACY_POS2_Y	200

struct legacy_ctx {
	igt_crtc_t *crtc;
	igt_plane_t *cursor;
	igt_colorop_t *color_pipeline;
	kms_colorop_t *colorops[3];
	struct igt_fb bg_fb, fb1, fb2;
	int size;
};

static void legacy_setup(data_t *data, igt_crtc_t *crtc, igt_plane_t *cursor,
			 int size, struct legacy_ctx *ctx)
{
	drmModeModeInfo mode;

	ctx->crtc = crtc;
	ctx->cursor = cursor;
	ctx->size = size;
	ctx->colorops[0] = &kms_colorop_ctm_3x3_half;
	ctx->colorops[1] = &kms_colorop_multiply_0_50;
	ctx->colorops[2] = NULL;

	ctx->color_pipeline = get_color_pipeline(&data->display, cursor,
						 ctx->colorops);
	igt_skip_on(!ctx->color_pipeline);

	set_fb_size(data->mode, size, &mode);
	igt_assert(igt_create_fb(data->drm_fd, size, size, DRM_FORMAT_ARGB8888,
				 DRM_FORMAT_MOD_LINEAR, &ctx->fb1));
	igt_assert(igt_create_fb(data->drm_fd, size, size, DRM_FORMAT_ARGB8888,
				 DRM_FORMAT_MOD_LINEAR, &ctx->fb2));
	paint_rectangles(data, &mode, colors_mult4, &ctx->fb1);
	paint_rectangles(data, &mode, colors_mult4_alt, &ctx->fb2);

	show_cursor_background(data, cursor, CURSOR_POS_X, CURSOR_POS_Y,
			       &ctx->bg_fb);
	igt_plane_set_fb(cursor, &ctx->fb1);
	igt_display_commit_atomic(&data->display, 0, NULL);

	/*
	 * Legacy cursor updates without a move use the position of the last
	 * legacy move, so make that the position set above.
	 */
	igt_assert_eq(drmModeMoveCursor(data->drm_fd, crtc->crtc_id,
					CURSOR_POS_X, CURSOR_POS_Y), 0);
}

static void legacy_apply_state(data_t *data, struct legacy_ctx *ctx,
			       enum legacy_state state)
{
	igt_display_t *display = &data->display;

	if (state == LEGACY_NONE)
		return;

	set_color_pipeline(display, ctx->cursor, ctx->colorops, ctx->color_pipeline);
	igt_display_commit_atomic(display, 0, NULL);

	if (state == LEGACY_DESELECTED) {
		igt_plane_set_color_pipeline(ctx->cursor, NULL);
		reset_colorops(ctx->colorops);
		igt_display_commit_atomic(display, 0, NULL);
	}
}

/* The legacy ioctls bypass igt's plane state, so clear everything explicitly */
static void legacy_cleanup(data_t *data, struct legacy_ctx *ctx)
{
	igt_plane_set_color_pipeline(ctx->cursor, NULL);
	reset_colorops(ctx->colorops);
	igt_plane_set_fb(ctx->cursor, NULL);
	hide_cursor_background(data, &ctx->bg_fb);
	igt_remove_fb(data->drm_fd, &ctx->fb1);
	igt_remove_fb(data->drm_fd, &ctx->fb2);
}

/* Reference CRC of a cursor with the colors a state is expected to give */
static void legacy_ref_crc(data_t *data, int size, const color_t *colors,
			   enum legacy_state state, int x, int y,
			   igt_crc_t *crc /* out */)
{
	kms_colorop_t *pipeline[] = { &kms_colorop_ctm_3x3_half,
				      &kms_colorop_multiply_0_50, NULL };
	kms_colorop_t *none[] = { NULL };
	color_t expected[3];

	transform_colors(colors, state == LEGACY_SET ? pipeline : none, expected);
	capture_ref_crc(data, data->output, expected, size, x, y, crc);
}

struct legacy_test {
	const char *name;
	/* The legacy ioctl(s) under test */
	void (*action)(data_t *data, struct legacy_ctx *ctx);
	/* What the cursor shows afterwards */
	const color_t *colors;
	int x, y;
};

static void legacy_move(data_t *data, struct legacy_ctx *ctx)
{
	igt_assert_eq(drmModeMoveCursor(data->drm_fd, ctx->crtc->crtc_id,
					LEGACY_POS2_X, LEGACY_POS2_Y), 0);
}

static void legacy_image_swap(data_t *data, struct legacy_ctx *ctx)
{
	igt_assert_eq(drmModeSetCursor2(data->drm_fd, ctx->crtc->crtc_id,
					ctx->fb2.gem_handle, ctx->size, ctx->size,
					0, 0), 0);
}

static void legacy_hide_show(data_t *data, struct legacy_ctx *ctx)
{
	igt_assert_eq(drmModeSetCursor2(data->drm_fd, ctx->crtc->crtc_id, 0, 0, 0,
					0, 0), 0);
	igt_assert_eq(drmModeSetCursor2(data->drm_fd, ctx->crtc->crtc_id,
					ctx->fb1.gem_handle, ctx->size, ctx->size,
					0, 0), 0);
}

static const struct legacy_test legacy_tests[] = {
	{ .name = "move", .action = legacy_move, .colors = colors_mult4,
	  .x = LEGACY_POS2_X, .y = LEGACY_POS2_Y },
	{ .name = "image-swap", .action = legacy_image_swap,
	  .colors = colors_mult4_alt, .x = CURSOR_POS_X, .y = CURSOR_POS_Y },
	{ .name = "hide-show", .action = legacy_hide_show,
	  .colors = colors_mult4, .x = CURSOR_POS_X, .y = CURSOR_POS_Y },
};

static void _test_cursor_legacy(data_t *data, igt_crtc_t *crtc,
				igt_plane_t *cursor, int size,
				enum legacy_state state,
				const struct legacy_test *test)
{
	struct legacy_ctx ctx;
	igt_crc_t crc_ref, crc;

	legacy_ref_crc(data, size, test->colors, state, test->x, test->y,
		       &crc_ref);

	legacy_setup(data, crtc, cursor, size, &ctx);
	legacy_apply_state(data, &ctx, state);
	test->action(data, &ctx);

	igt_wait_for_vblank(crtc);
	igt_pipe_crc_collect_crc(data->pipe_crc, &crc);

	legacy_cleanup(data, &ctx);
	check_crc_equal(&crc_ref, &crc);
}

static void test_cursor_legacy(data_t *data, igt_crtc_t *crtc,
			       const struct legacy_test *test)
{
	static const int sizes[] = { 64, 128, 256 };
	igt_plane_t *cursor = igt_crtc_get_plane_type(crtc, DRM_PLANE_TYPE_CURSOR);
	uint64_t max_size = 0;

	igt_require(cursor);
	igt_require(igt_plane_has_prop(cursor, IGT_PLANE_COLOR_PIPELINE));
	igt_assert_eq(drmGetCap(data->drm_fd, DRM_CAP_CURSOR_WIDTH, &max_size), 0);

	for (int i = 0; i < ARRAY_SIZE(sizes); i++) {
		if (sizes[i] > max_size)
			break;

		for (int state = 0; state < LEGACY_NUM_STATES; state++)
			igt_dynamic_f("pipe-%s-%d-%s", igt_crtc_name(crtc),
				      sizes[i], legacy_state_names[state])
				_test_cursor_legacy(data, crtc, cursor, sizes[i],
						    state, test);
	}
}

struct legacy_vblank_test {
	const char *name;
	/* The legacy cursor ioctl flag, and what it changes */
	uint32_t flag;
};

static const struct legacy_vblank_test legacy_vblank_tests[] = {
	{ .name = "move", .flag = DRM_MODE_CURSOR_MOVE },
	{ .name = "bo", .flag = DRM_MODE_CURSOR_BO },
};

static void legacy_vblank_args(struct legacy_ctx *ctx, uint32_t flag,
			       struct drm_mode_cursor arg[2] /* out */)
{
	for (int i = 0; i < 2; i++) {
		arg[i] = (struct drm_mode_cursor){
			.flags = flag,
			.crtc_id = ctx->crtc->crtc_id,
		};

		if (flag == DRM_MODE_CURSOR_MOVE) {
			arg[i].x = i ? LEGACY_POS2_X : CURSOR_POS_X;
			arg[i].y = i ? LEGACY_POS2_Y : CURSOR_POS_Y;
		} else {
			arg[i].handle = i ? ctx->fb2.gem_handle : ctx->fb1.gem_handle;
			arg[i].width = ctx->size;
			arg[i].height = ctx->size;
		}
	}
}

/*
 * Like kms_cursor_legacy, calibrate how many legacy cursor updates fit in a
 * vblank, here with no pipeline selected. Then the same number of updates
 * must not take more than one vblank in any of the pipeline states, as it is
 * allowed to for the slow path.
 */
static void _test_cursor_legacy_updates_per_vblank(data_t *data, igt_crtc_t *crtc,
						   igt_plane_t *cursor,
						   enum legacy_state state,
						   const struct legacy_vblank_test *test,
						   int *target)
{
	struct drm_mode_cursor arg[2];
	struct legacy_ctx ctx;
	unsigned int start, vblanks;

	legacy_setup(data, crtc, cursor, 64, &ctx);
	legacy_vblank_args(&ctx, test->flag, arg);

	/* Calibrating is slow, do it once per pipe, while no pipeline is selected */
	if (!*target)
		*target = igt_crtc_get_cursor_updates_per_vblank(&data->display,
								 crtc, &arg[0]);
	legacy_apply_state(data, &ctx, state);

	start = igt_crtc_get_vblank(crtc, DRM_VBLANK_NEXTONMISS);
	igt_assert_eq(igt_crtc_get_vblank(crtc, 0), start);
	for (int n = 0; n < *target; n++)
		do_ioctl(data->drm_fd, DRM_IOCTL_MODE_CURSOR, &arg[n & 1]);
	vblanks = igt_crtc_get_vblank(crtc, 0) - start;

	igt_info("%d %s updates took %u vblanks\n", *target, test->name, vblanks);

	legacy_cleanup(data, &ctx);
	igt_assert_lte(vblanks, 1);
}

static void test_cursor_legacy_updates_per_vblank(data_t *data, igt_crtc_t *crtc,
						  const struct legacy_vblank_test *test)
{
	igt_plane_t *cursor = igt_crtc_get_plane_type(crtc, DRM_PLANE_TYPE_CURSOR);
	int target = 0;

	igt_require(cursor);
	igt_require(igt_plane_has_prop(cursor, IGT_PLANE_COLOR_PIPELINE));

	/* The states run in order, so the first one calibrates for the others */
	for (int state = 0; state < LEGACY_NUM_STATES; state++)
		igt_dynamic_f("pipe-%s-%s", igt_crtc_name(crtc),
			      legacy_state_names[state])
			_test_cursor_legacy_updates_per_vblank(data, crtc, cursor,
							       state, test, &target);
}

static void
run_tests_for_plane(data_t *data)
{
	igt_crtc_t *crtc;
	igt_output_t *output = NULL;
	static const color_t colors_rgb[] = {
	        { 1.0, 0.0, 0.0 },
	        { 0.0, 1.0, 0.0 },
	        { 0.0, 0.0, 1.0 },
	};
	static const color_t colors_red_to_blue[] = {
		{ 0.0, 0.0, 1.0 },
		{ 0.0, 1.0, 0.0 },
		{ 0.0, 0.0, 1.0 },
	};
	static const color_t colors_red_and_green[] = {
		{ 1.0, 1.0, 0.0 },
		{ 1.0, 1.0, 0.0 },
		{ 1.0, 1.0, 0.0 }
	};
	static const color_t colors_only_green[] = {
		{ 0.0, 1.0, 0.0 },
		{ 0.0, 1.0, 0.0 },
		{ 0.0, 1.0, 0.0 }
	};
	const igt_matrix_3x4_t ctm_red_to_blue = { {
		0.0, 0.0, 0.0, 0.0,
		0.0, 1.0, 0.0, 0.0,
		1.0, 0.0, 1.0, 0.0,
	} };
	const igt_matrix_3x4_t ctm_linear = { {
		1.0, 0.0, 0.0, 0.0,
		0.0, 1.0, 0.0, 0.0,
		0.0, 0.0, 1.0, 0.0,
	} };
	kms_colorop_t lut1d_linear = {
		.type = KMS_COLOROP_CUSTOM_LUT1D,
		.name = "Pre/Post CSC GAMMA (linear LUT)",
		.lut1d = &igt_1dlut_linear,
		.transform = &igt_color_linear,
	};
	kms_colorop_t lut1d_max = {
		.type = KMS_COLOROP_CUSTOM_LUT1D,
		.lut1d = &igt_1dlut_max,
		.name = "Pre/Post CSC GAMMA (max LUT)",
		.transform = &igt_color_max,
	};
	kms_colorop_t lut3d = {
		.type = KMS_COLOROP_LUT3D,
		.lut3d = &igt_3dlut_17_green_only,
		.lut3d_info = {
			.size = 17,
			.interpolation = DRM_COLOROP_LUT3D_INTERPOLATION_TETRAHEDRAL,
		},
		.name = "3dlut passing only green channel (RGB order)",
		.transform = NULL,
	};
	kms_colorop_t ctm_3x4 = {
		.type = KMS_COLOROP_CTM_3X4,
		.name = "CTM 3X4 (red to blue)",
		.matrix_3x4 = &ctm_red_to_blue,
	};
	kms_colorop_t ctm_3x4_linear = {
		.type = KMS_COLOROP_CTM_3X4,
		.name = "CTM 3X4 (linear)",
		.matrix_3x4 = &ctm_linear,
	};

	struct {
		const char *name;
		const color_t *fb_colors;
		const color_t *exp_colors;
		kms_colorop_t *colorops[MAX_COLOROPS];
	} plane_colorops_tests[] = {
		{ .name = "lut1d",
		  .fb_colors = colors_rgb,
		  .exp_colors = colors_rgb,
		  .colorops = { &lut1d_max, NULL },
		},
		{ .name = "lut1d-pre-ctm3x4",
		  .fb_colors = colors_rgb,
		  .exp_colors = colors_rgb,
		  .colorops = { &lut1d_max, &ctm_3x4_linear, NULL },
		},
		{ .name = "lut1d-post-ctm3x4",
		  .fb_colors = colors_rgb,
		  .exp_colors = colors_rgb,
		  .colorops = { &ctm_3x4_linear, &lut1d_max, NULL },
		},
		{ .name = "ctm3x4",
		  .fb_colors = colors_rgb,
		  .exp_colors = colors_red_to_blue,
		  .colorops = { &ctm_3x4, NULL },
		},
		{ .name = "lut1d-ctm3x4",
		  .fb_colors = colors_rgb,
		  .exp_colors = colors_red_to_blue,
		  .colorops = { &lut1d_max, &ctm_3x4, NULL },
		},
		{ .name = "ctm3x4-lut1d",
		  .fb_colors = colors_rgb,
		  .exp_colors = colors_red_to_blue,
		  .colorops = { &ctm_3x4, &lut1d_max, NULL },
		},
		{ .name = "lut1d-lut1d",
		  .fb_colors = colors_rgb,
		  .exp_colors = colors_rgb,
		  .colorops = { &lut1d_linear, &lut1d_max, NULL },
		},
		{ .name = "lut1d-ctm3x4-lut1d",
		  .fb_colors = colors_rgb,
		  .exp_colors = colors_red_to_blue,
		  .colorops = { &lut1d_linear, &ctm_3x4, &lut1d_max, NULL },
		},
		{ .name = "lut3d-green-only",
		  .fb_colors = colors_red_and_green,
		  .exp_colors = colors_only_green,
		  .colorops = { &lut3d, NULL },
		},
		/* exp_colors left out: computed from the colorops in software */
		{ .name = "ctm3x3-identity", .fb_colors = colors_mult4,
		  .colorops = { &kms_colorop_ctm_3x3_identity, NULL } },
		{ .name = "ctm3x3-red-to-blue", .fb_colors = colors_mult4,
		  .colorops = { &kms_colorop_ctm_3x3_red_to_blue, NULL } },
		{ .name = "ctm3x3-green-to-red", .fb_colors = colors_mult4,
		  .colorops = { &kms_colorop_ctm_3x3_green_to_red, NULL } },
		{ .name = "ctm3x3-blue-to-red", .fb_colors = colors_mult4,
		  .colorops = { &kms_colorop_ctm_3x3_blue_to_red, NULL } },
		{ .name = "ctm3x3-zero", .fb_colors = colors_mult4,
		  .colorops = { &kms_colorop_ctm_3x3_zero, NULL } },
		{ .name = "ctm3x3-0-25", .fb_colors = colors_mult4,
		  .colorops = { &kms_colorop_ctm_3x3_quarter, NULL } },
		{ .name = "ctm3x3-0-50", .fb_colors = colors_mult4,
		  .colorops = { &kms_colorop_ctm_3x3_half, NULL } },
		{ .name = "ctm3x3-0-75", .fb_colors = colors_mult4,
		  .colorops = { &kms_colorop_ctm_3x3_three_quarter, NULL } },
		{ .name = "ctm3x3-double", .fb_colors = colors_mult4,
		  .colorops = { &kms_colorop_ctm_3x3_double, NULL } },
		{ .name = "ctm3x3-negative", .fb_colors = colors_mult4,
		  .colorops = { &kms_colorop_ctm_3x3_negative, NULL } },
		{ .name = "ctm3x3-signed", .fb_colors = colors_mult4,
		  .colorops = { &kms_colorop_ctm_3x3_signed, NULL } },
		{ .name = "multiplier-zero", .fb_colors = colors_mult4,
		  .colorops = { &kms_colorop_multiply_zero, NULL } },
		{ .name = "multiplier-0-25", .fb_colors = colors_mult4,
		  .colorops = { &kms_colorop_multiply_0_25, NULL } },
		{ .name = "multiplier-0-50", .fb_colors = colors_mult4,
		  .colorops = { &kms_colorop_multiply_0_50, NULL } },
		{ .name = "multiplier-0-75", .fb_colors = colors_mult4,
		  .colorops = { &kms_colorop_multiply_0_75, NULL } },
		{ .name = "ctm3x3-multiplier", .fb_colors = colors_mult4,
		  .colorops = { &kms_colorop_ctm_3x3_half, &kms_colorop_multiply_0_50, NULL } },
		/* The matrix result is above 1.0 and must not be clamped before the multiplier */
		{ .name = "ctm3x3-double-multiplier-0-50", .fb_colors = colors_mult4,
		  .colorops = { &kms_colorop_ctm_3x3_double, &kms_colorop_multiply_0_50, NULL } },
	};

	for (int i = 0; i < ARRAY_SIZE(plane_colorops_tests); i++) {
		igt_describe_f("Test plane color pipeline with colorops: %s", plane_colorops_tests[i].name);
		igt_subtest_with_dynamic_f("plane-%s", plane_colorops_tests[i].name) {
			for_each_crtc_with_single_output(&data->display, crtc,
							 output) {
				data->output = output;

				if (!crtc_output_combo_valid(data, crtc))
					continue;

				test_setup(data,
					   crtc);

				test_plane_colorops(data, crtc,
						    plane_colorops_tests[i].fb_colors,
						    plane_colorops_tests[i].exp_colors,
						    plane_colorops_tests[i].colorops);
				test_cleanup(data);
			}
		}
	}
	igt_describe("Test that the multiplier colorop accepts its advertised range and rejects values outside of it");
	igt_subtest_with_dynamic("plane-multiplier-range") {
		for_each_crtc_with_single_output(&data->display, crtc, output) {
			data->output = output;

			if (!crtc_output_combo_valid(data, crtc))
				continue;

			test_setup(data, crtc);
			test_multiplier_range(data, crtc);
			test_cleanup(data);
		}
	}
	for (int i = 0; i < ARRAY_SIZE(legacy_tests); i++) {
		igt_describe_f("Test that the legacy cursor ioctl %s keeps the cursor colors with a cursor color pipeline",
			       legacy_tests[i].name);
		igt_subtest_with_dynamic_f("cursor-legacy-%s", legacy_tests[i].name) {
			for_each_crtc_with_single_output(&data->display, crtc, output) {
				data->output = output;

				if (!crtc_output_combo_valid(data, crtc))
					continue;

				test_setup(data, crtc);
				test_cursor_legacy(data, crtc, &legacy_tests[i]);
				test_cleanup(data);
			}
		}
	}
	for (int i = 0; i < ARRAY_SIZE(legacy_vblank_tests); i++) {
		igt_describe_f("Test that a batch of legacy cursor %s ioctls fits in at most one vblank with a cursor color pipeline",
			       legacy_vblank_tests[i].name);
		igt_subtest_with_dynamic_f("cursor-legacy-%s-updates-per-vblank",
					   legacy_vblank_tests[i].name) {
			for_each_crtc_with_single_output(&data->display, crtc, output) {
				data->output = output;

				if (!crtc_output_combo_valid(data, crtc))
					continue;

				test_setup(data, crtc);
				test_cursor_legacy_updates_per_vblank(data, crtc,
								      &legacy_vblank_tests[i]);
				test_cleanup(data);
			}
		}
	}
}

/*
 * Capture reference CRC by converting a YUV framebuffer to RGB in software
 * using igt_fb_convert(), then displaying the resulting XRGB8888 framebuffer.
 */
static void
capture_sw_converted_ref_crc(data_t *data, igt_output_t *output,
			     struct igt_fb *yuv_fb, igt_crc_t *crc /* out */)
{
	struct igt_fb rgb_ref_fb;
	igt_plane_t *primary;
	char *crc_str;
	int ret;

	primary = igt_output_get_plane(output, DRM_PLANE_TYPE_PRIMARY);

	/* Convert YUV fb to XRGB8888 in software (uses igt_ycbcr_to_rgb_matrix) */
	igt_fb_convert(&rgb_ref_fb, yuv_fb, DRM_FORMAT_XRGB8888,
		       DRM_FORMAT_MOD_LINEAR);

	igt_plane_set_fb(primary, &rgb_ref_fb);
	ret = igt_display_try_commit_atomic(&data->display, 0, NULL);
	igt_assert(!ret);

	igt_wait_for_vblank(primary->crtc);
	igt_pipe_crc_collect_crc(data->pipe_crc, crc);

	igt_plane_set_fb(primary, NULL);
	igt_display_commit_atomic(&data->display, 0, NULL);

	igt_remove_fb(data->drm_fd, &rgb_ref_fb);

	crc_str = igt_crc_to_string(crc);
	igt_debug("CRC for SW-converted reference fb: %s\n", crc_str);
	free(crc_str);
}

static void test_plane_fixed_matrix_colorops(data_t *data, igt_crtc_t *crtc,
					     const color_t *fb_colors,
					     kms_colorop_t *colorops[])
{
	igt_output_t *output = data->output;
	drmModeModeInfo *mode = data->mode;
	igt_crc_t ref_crc;
	struct igt_fb yuv_fb;
	enum igt_color_encoding encoding;
	enum igt_color_range range;

	igt_assert(colorops[0]);
	igt_assert_eq(colorops[0]->type, KMS_COLOROP_FIXED_MATRIX);

	encoding = colorops[0]->fixed_matrix_info.encoding;
	range = colorops[0]->fixed_matrix_info.range;

	igt_assert(igt_create_fb_with_bo_size(data->drm_fd,
					      mode->hdisplay,
					      mode->vdisplay,
					      DRM_FORMAT_YUYV,
					      DRM_FORMAT_MOD_LINEAR,
					      encoding, range,
					      &yuv_fb, 0, 0));
	paint_rectangles(data, mode, fb_colors, &yuv_fb);

	capture_sw_converted_ref_crc(data, output, &yuv_fb, &ref_crc);
	igt_remove_fb(data->drm_fd, &yuv_fb);

	test_colorops_on_planes(data, crtc, fb_colors, NULL, &ref_crc, colorops,
				DRM_FORMAT_YUYV);
}

/**
 * SUBTEST: plane-multiplier-range
 * Description: Test that the multiplier colorop accepts the ends of its
 *		advertised range and rejects values outside of it.
 */

/**
 * SUBTEST: cursor-legacy-%s
 * Description: Test that the legacy cursor ioctls keep the cursor colors with a cursor color pipeline: %arg[1].
 *
 * arg[1]:
 *
 * @move:	legacy cursor move
 * @image-swap:	legacy cursor image swap to another image of the same size
 * @hide-show:	legacy cursor hide, then show again
 */

/**
 * SUBTEST: cursor-legacy-%s-updates-per-vblank
 * Description: Test that a batch of legacy cursor ioctls fits in at most one vblank with a cursor color pipeline: %arg[1].
 *
 * arg[1]:
 *
 * @move:	legacy cursor moves
 * @bo:		legacy cursor image swaps
 */

/**
 * SUBTEST: plane-fixed-matrix-%s
 * Description: Test FIXED_MATRIX colorop for color space conversion: %arg[1].
 *
 * arg[1]:
 *
 * @yuv-rgb-bt601:		YUV BT.601 full range to RGB BT.601
 * @yuv-rgb-bt709:		YUV BT.709 full range to RGB BT.709
 * @yuv-rgb-bt2020:		YUV BT.2020 full range to RGB BT.2020
 * @yuv-rgb-bt601-lim:		YUV BT.601 limited range to RGB BT.601
 * @yuv-rgb-bt709-lim:		YUV BT.709 limited range to RGB BT.709
 * @yuv-rgb-bt2020-lim:	YUV BT.2020 limited range to RGB BT.2020
 * @yuv-rgb-bt601-lut1d:	YUV BT.601 full range to RGB BT.601, then 1D LUT
 * @yuv-rgb-bt709-lut1d:	YUV BT.709 full range to RGB BT.709, then 1D LUT
 * @yuv-rgb-bt2020-lut1d:	YUV BT.2020 full range to RGB BT.2020, then 1D LUT
 * @yuv-rgb-bt601-lim-lut1d:	YUV BT.601 limited range to RGB BT.601, then 1D LUT
 * @yuv-rgb-bt709-lim-lut1d:	YUV BT.709 limited range to RGB BT.709, then 1D LUT
 * @yuv-rgb-bt2020-lim-lut1d:	YUV BT.2020 limited range to RGB BT.2020, then 1D LUT
 */

static void
run_tests_for_fixed_matrix(data_t *data)
{
	igt_crtc_t *crtc;
	igt_output_t *output = NULL;

	static const color_t colors_rgb[] = {
		{ 1.0, 0.0, 0.0 },
		{ 0.0, 1.0, 0.0 },
		{ 0.0, 0.0, 1.0 },
	};

	kms_colorop_t lut1d_linear = {
		.type = KMS_COLOROP_CUSTOM_LUT1D,
		.name = "1D LUT (linear)",
		.lut1d = &igt_1dlut_linear,
		.transform = &igt_color_linear,
	};

	kms_colorop_t fixed_matrix_yuv601_rgb601 = {
		.type = KMS_COLOROP_FIXED_MATRIX,
		.name = "FIXED_MATRIX YUV601 to RGB601",
		.fixed_matrix_info = {
			.fixed_matrix_type = KMS_COLOROP_FIXED_MATRIX_YCBCR601_FULL_RGB,
			.encoding = IGT_COLOR_YCBCR_BT601,
			.range = IGT_COLOR_YCBCR_FULL_RANGE,
		},
	};
	kms_colorop_t fixed_matrix_yuv709_rgb709 = {
		.type = KMS_COLOROP_FIXED_MATRIX,
		.name = "FIXED_MATRIX YUV709 to RGB709",
		.fixed_matrix_info = {
			.fixed_matrix_type = KMS_COLOROP_FIXED_MATRIX_YCBCR709_FULL_RGB,
			.encoding = IGT_COLOR_YCBCR_BT709,
			.range = IGT_COLOR_YCBCR_FULL_RANGE,
		},
	};
	kms_colorop_t fixed_matrix_yuv2020_rgb2020 = {
		.type = KMS_COLOROP_FIXED_MATRIX,
		.name = "FIXED_MATRIX YUV2020 to RGB2020",
		.fixed_matrix_info = {
			.fixed_matrix_type = KMS_COLOROP_FIXED_MATRIX_YCBCR2020_NC_FULL_RGB,
			.encoding = IGT_COLOR_YCBCR_BT2020,
			.range = IGT_COLOR_YCBCR_FULL_RANGE,
		},
	};
	kms_colorop_t fixed_matrix_yuv601_rgb601_lim = {
		.type = KMS_COLOROP_FIXED_MATRIX,
		.name = "FIXED_MATRIX YUV601 limited to RGB601",
		.fixed_matrix_info = {
			.fixed_matrix_type = KMS_COLOROP_FIXED_MATRIX_YCBCR601_LIMITED_RGB,
			.encoding = IGT_COLOR_YCBCR_BT601,
			.range = IGT_COLOR_YCBCR_LIMITED_RANGE,
		},
	};
	kms_colorop_t fixed_matrix_yuv709_rgb709_lim = {
		.type = KMS_COLOROP_FIXED_MATRIX,
		.name = "FIXED_MATRIX YUV709 limited to RGB709",
		.fixed_matrix_info = {
			.fixed_matrix_type = KMS_COLOROP_FIXED_MATRIX_YCBCR709_LIMITED_RGB,
			.encoding = IGT_COLOR_YCBCR_BT709,
			.range = IGT_COLOR_YCBCR_LIMITED_RANGE,
		},
	};
	kms_colorop_t fixed_matrix_yuv2020_rgb2020_lim = {
		.type = KMS_COLOROP_FIXED_MATRIX,
		.name = "FIXED_MATRIX YUV2020 limited to RGB2020",
		.fixed_matrix_info = {
			.fixed_matrix_type = KMS_COLOROP_FIXED_MATRIX_YCBCR2020_NC_LIMITED_RGB,
			.encoding = IGT_COLOR_YCBCR_BT2020,
			.range = IGT_COLOR_YCBCR_LIMITED_RANGE,
		},
	};

	struct {
		const char *name;
		const color_t *fb_colors;
		kms_colorop_t *colorops[MAX_COLOROPS];
	} fixed_matrix_tests[] = {
		{ .name = "yuv-rgb-bt601",
		  .fb_colors = colors_rgb,
		  .colorops = { &fixed_matrix_yuv601_rgb601, NULL },
		},
		{ .name = "yuv-rgb-bt709",
		  .fb_colors = colors_rgb,
		  .colorops = { &fixed_matrix_yuv709_rgb709, NULL },
		},
		{ .name = "yuv-rgb-bt2020",
		  .fb_colors = colors_rgb,
		  .colorops = { &fixed_matrix_yuv2020_rgb2020, NULL },
		},
		{ .name = "yuv-rgb-bt601-lim",
		  .fb_colors = colors_rgb,
		  .colorops = { &fixed_matrix_yuv601_rgb601_lim, NULL },
		},
		{ .name = "yuv-rgb-bt709-lim",
		  .fb_colors = colors_rgb,
		  .colorops = { &fixed_matrix_yuv709_rgb709_lim, NULL },
		},
		{ .name = "yuv-rgb-bt2020-lim",
		  .fb_colors = colors_rgb,
		  .colorops = { &fixed_matrix_yuv2020_rgb2020_lim, NULL },
		},
		{ .name = "yuv-rgb-bt601-lut1d",
		  .fb_colors = colors_rgb,
		  .colorops = { &fixed_matrix_yuv601_rgb601, &lut1d_linear, NULL },
		},
		{ .name = "yuv-rgb-bt709-lut1d",
		  .fb_colors = colors_rgb,
		  .colorops = { &fixed_matrix_yuv709_rgb709, &lut1d_linear, NULL },
		},
		{ .name = "yuv-rgb-bt2020-lut1d",
		  .fb_colors = colors_rgb,
		  .colorops = { &fixed_matrix_yuv2020_rgb2020, &lut1d_linear, NULL },
		},
		{ .name = "yuv-rgb-bt601-lim-lut1d",
		  .fb_colors = colors_rgb,
		  .colorops = { &fixed_matrix_yuv601_rgb601_lim, &lut1d_linear, NULL },
		},
		{ .name = "yuv-rgb-bt709-lim-lut1d",
		  .fb_colors = colors_rgb,
		  .colorops = { &fixed_matrix_yuv709_rgb709_lim, &lut1d_linear, NULL },
		},
		{ .name = "yuv-rgb-bt2020-lim-lut1d",
		  .fb_colors = colors_rgb,
		  .colorops = { &fixed_matrix_yuv2020_rgb2020_lim, &lut1d_linear, NULL },
		},
	};

	for (int i = 0; i < ARRAY_SIZE(fixed_matrix_tests); i++) {
		igt_describe_f("Test FIXED_MATRIX pipeline: plane-fixed-matrix-%s",
			       fixed_matrix_tests[i].name);
		igt_subtest_with_dynamic_f("plane-fixed-matrix-%s",
					   fixed_matrix_tests[i].name) {
			for_each_crtc_with_single_output(&data->display, crtc,
							 output) {
				data->output = output;

				if (!crtc_output_combo_valid(data, crtc))
					continue;

				test_setup(data, crtc);

				test_plane_fixed_matrix_colorops(data, crtc,
								 fixed_matrix_tests[i].fb_colors,
								 fixed_matrix_tests[i].colorops);
				test_cleanup(data);
			}
		}
	}
}

static int opt_handler(int opt, int opt_index, void *opt_data)
{
	if (opt != 'r')
		return IGT_OPT_HANDLER_ERROR;

	report_only = true;
	return IGT_OPT_HANDLER_SUCCESS;
}

static const char *help_str =
	"  --report-only\tReport CRC mismatches, don't fail the tests\n";

static struct option long_opts[] = {
	{ "report-only", no_argument, NULL, 'r' },
	{ 0, 0, 0, 0 }
};

int igt_main_args("", long_opts, help_str, opt_handler, NULL)
{
	int has_plane_color_pipeline = 0;
	data_t data = {};

	igt_fixture() {
		data.drm_fd = drm_open_driver_master(DRIVER_INTEL | DRIVER_XE);

		/*
		 * Plane color pipeline support requires atomic modesetting.
		 * The atomic capability is enabled here as a prerequisite;
		 * igt_display_require() will reinitialize the display state.
		 */

		if (drmSetClientCap(data.drm_fd, DRM_CLIENT_CAP_ATOMIC, 1) == 0)
			data.display.is_atomic = 1;

		if (drmSetClientCap(data.drm_fd, DRM_CLIENT_CAP_PLANE_COLOR_PIPELINE, 1) == 0)
			has_plane_color_pipeline = 1;

		kmstest_set_vt_graphics_mode();

		igt_display_require(&data.display, data.drm_fd);
		data.display.has_plane_color_pipeline = has_plane_color_pipeline;
		igt_require(data.display.is_atomic);
	}

	igt_subtest_group()
		run_tests_for_plane(&data);

	igt_subtest_group()
		run_tests_for_fixed_matrix(&data);

	igt_fixture() {
		igt_display_fini(&data.display);
		drm_close_driver(data.drm_fd);
	}
}
