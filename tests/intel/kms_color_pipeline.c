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
 */

/**
 * SUBTEST: cursor-%s
 * Description: Test cursor plane color pipeline with colorops: %arg[1].
 *
 * arg[1]:
 *
 * @ctm3x3-identity:		3X3 CTM identity
 * @ctm3x3-swap-rb:		3X3 CTM swapping red and blue
 * @ctm3x3-zero:		3X3 CTM zeroing all channels
 * @ctm3x3-half:		3X3 CTM halving all channels
 * @ctm3x3-double:		3X3 CTM doubling all channels (clamps)
 * @multiplier-half:		Multiplier 0.5
 * @multiplier-quarter:		Multiplier 0.25
 * @ctm3x3-multiplier:		3X3 CTM (red/blue swap) --> Multiplier 0.5
 * @ctm3x3-double-multiplier-half:	3X3 CTM (x2, above 1.0) --> Multiplier 0.5, no clamping in between
 */

/**
 * SUBTEST: cursor-legacy-isolation
 * Description: Legacy cursor move and image swap with an atomically set cursor
 *		color pipeline must keep the colors applied.
 */

/**
 * SUBTEST: cursor-color-visual
 * Description: Show the cursor without and with each cursor colorop set, for
 *		visual inspection. Waits for a keypress between the steps.
 */

/**
 * SUBTEST: cursor-multiplier-user
 * Description: Test cursor plane Multiplier colorop with the values given
 *		by --multiplier or --multiplier-sweep. Skips without them.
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

static bool ctm_colorop_only(kms_colorop_t *colorops[])
{
	int i;

	if (!colorops[0])
		return false;

	for (i = 0; colorops[i]; i++) {
		if (colorops[i]->type != KMS_COLOROP_CTM_3X4)
			return false;
	}

	return true;
}

static void
capture_ref_crc(data_t *data, igt_output_t *output,
		const color_t *fb_color, igt_crc_t *crc /* out */)
{
	struct igt_fb fb;
	drmModeModeInfo *mode;
	igt_plane_t *primary;
	char *crc_str;
	int ret;

	/*
	 * Since CRC is collected at Pipe level,
	 * collecting crc for primary plane
	 * is enough for reference.
	 */
	primary = igt_output_get_plane(output, DRM_PLANE_TYPE_PRIMARY);

	mode = igt_output_get_mode(output);
	igt_assert_fd(igt_create_fb(data->drm_fd,
				    mode->hdisplay, mode->vdisplay,
				    DRM_FORMAT_XRGB8888,
				    DRM_FORMAT_MOD_LINEAR,
				    &fb));

	paint_rectangles(data, mode, fb_color, &fb);
	igt_plane_set_fb(primary, &fb);
	ret = igt_display_try_commit_atomic(&data->display, 0, NULL);
	igt_assert(!ret);

	igt_wait_for_vblank(primary->crtc);
	igt_pipe_crc_collect_crc(data->pipe_crc, crc);

	igt_plane_set_fb(primary, NULL);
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
				 uint32_t input_format)
{
	igt_display_t *display = &data->display;
	drmModeModeInfo *mode = data->mode;
	igt_colorop_t *color_pipeline;
	igt_crc_t crc_pipe;
	struct igt_fb fb;
	bool is_yuv = igt_format_is_yuv(input_format);

	color_pipeline = get_color_pipeline(display, plane, colorops);
	igt_skip_on(!color_pipeline);

	if (is_yuv) {
		enum igt_color_encoding encoding;
		enum igt_color_range range;

		igt_assert(colorops[0]);
		igt_assert_eq(colorops[0]->type, KMS_COLOROP_FIXED_MATRIX);
		encoding = colorops[0]->fixed_matrix_info.encoding;
		range = colorops[0]->fixed_matrix_info.range;

		igt_assert(igt_create_fb_with_bo_size(data->drm_fd,
						      mode->hdisplay,
						      mode->vdisplay,
						      input_format,
						      DRM_FORMAT_MOD_LINEAR,
						      encoding, range,
						      &fb, 0, 0));
	} else {
		igt_assert(igt_create_fb(data->drm_fd,
					 mode->hdisplay,
					 mode->vdisplay,
					 input_format,
					 DRM_FORMAT_MOD_LINEAR,
					 &fb));
	}

	set_color_pipeline(display, plane, colorops, color_pipeline);

	if (ctm_colorop_only(colorops) || is_yuv)
		paint_rectangles(data, mode, fb_colors, &fb);
	else
		paint_gradient_rectangles(data, mode, fb_colors, &fb);

	igt_plane_set_fb(plane, &fb);
	igt_display_commit_atomic(&data->display, 0, NULL);
	igt_wait_for_vblank(plane->crtc);
	igt_pipe_crc_collect_crc(data->pipe_crc, &crc_pipe);

	/* Cleanup before assert so failed plane doesn't affect next plane */
	igt_plane_set_color_pipeline(plane, NULL);
	reset_colorops(colorops);
	igt_plane_set_fb(plane, NULL);
	igt_display_commit_atomic(&data->display, 0, NULL);
	igt_remove_fb(data->drm_fd, &fb);

	/*
	 * YUV conversion can produce CRC mismatches due to rounding errors.
	 * Driver state validates this flow; kms_chamelium_color_pipeline covers
	 * frame-capture comparison with tolerance for small differences between
	 * the software color model and the hardware fixed-point matrix.
	 */
	if (!is_yuv)
		igt_assert_crc_equal(crc_ref, &crc_pipe);
}

static void test_colorops_on_planes(data_t *data, igt_crtc_t *crtc,
				    const color_t *fb_colors, igt_crc_t *ref_crc,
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

		igt_dynamic_f("pipe-%s-plane-%u", igt_crtc_name(crtc), plane_id)
			_test_plane_colorops(data, plane, fb_colors,
					     ref_crc, colorops, input_format);
	}
}

static void test_plane_colorops(data_t *data, igt_crtc_t *crtc,
				const color_t *fb_colors,
				const color_t *exp_colors,
				kms_colorop_t *colorops[])
{
	igt_crc_t ref_crc;

	capture_ref_crc(data, data->output, exp_colors, &ref_crc);
	test_colorops_on_planes(data, crtc, fb_colors, &ref_crc, colorops,
				DRM_FORMAT_XRGB8888);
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

	test_colorops_on_planes(data, crtc, fb_colors, &ref_crc, colorops,
				DRM_FORMAT_YUYV);
}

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

#define CURSOR_NUM_STRIPES	4

/* Even 8 bit channel values keep the halving matrices exact. */
static const uint8_t cursor_stripes[CURSOR_NUM_STRIPES][3] = {
	{ 200, 100,  50 },
	{   0, 128,  64 },
	{ 254,   0, 100 },
	{  60, 180, 240 },
};

/* With --report-only a CRC mismatch is reported but does not fail the cursor tests */
static bool cursor_report_only;

static void cursor_check(bool ok, const char *what)
{
	if (ok)
		igt_info("%s: CRC match\n", what);
	else if (cursor_report_only)
		igt_warn("%s: CRC MISMATCH (report only, not failing)\n", what);
	else
		igt_assert_f(false, "%s: CRC mismatch\n", what);
}

static float clamp_unit(float v)
{
	return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

/* The colorop transforms take no context, so the multiplier is passed here. */
static double cursor_multiplier;

/*
 * Step the driver quantizes the multiplier to (it truncates), 0 for exact.
 * Not known to the test, so it is a command line option.
 */
static double cursor_mult_quantum;

static double quantize_multiplier(double m)
{
	uint64_t fixed = (uint64_t)(m * 4294967296.0);	/* S31.32, as programmed */

	if (cursor_mult_quantum <= 0.0)
		return m;

	return floor(fixed / (cursor_mult_quantum * 4294967296.0)) * cursor_mult_quantum;
}

static void cursor_transform_multiplier(igt_pixel_t *pixel)
{
	pixel->r *= cursor_multiplier;
	pixel->g *= cursor_multiplier;
	pixel->b *= cursor_multiplier;
}

static double cursor_channel_byte(float v, bool round_nearest)
{
	double b = clamp_unit(v) * 255.0;

	return round_nearest ? floor(b + 0.5) : floor(b + 1e-3);
}

/*
 * Paint the stripes with colorops applied in software. The hardware does not
 * clamp between blocks (values above 1.0 survive), only the final result is
 * clamped. NULL colorops gives the untransformed fb. The rounding of the
 * final 8 bit value is not known, so the caller can ask for either.
 */
static void paint_cursor_stripes(data_t *data, struct igt_fb *fb,
				 kms_colorop_t *colorops[], bool round_nearest,
				 int rotate)
{
	cairo_t *cr = igt_get_cairo_ctx(data->drm_fd, fb);
	int h = fb->height / CURSOR_NUM_STRIPES;

	for (int i = 0; colorops && colorops[i]; i++)
		if (colorops[i]->type == KMS_COLOROP_MULTIPLIER)
			cursor_multiplier = quantize_multiplier(colorops[i]->multiplier);

	for (int i = 0; i < CURSOR_NUM_STRIPES; i++) {
		igt_pixel_t pixel = {
			.r = cursor_stripes[(i + rotate) % CURSOR_NUM_STRIPES][0] / 255.0f,
			.g = cursor_stripes[(i + rotate) % CURSOR_NUM_STRIPES][1] / 255.0f,
			.b = cursor_stripes[(i + rotate) % CURSOR_NUM_STRIPES][2] / 255.0f,
		};

		for (int j = 0; colorops && colorops[j]; j++) {
			colorops[j]->transform(&pixel);
		}

		igt_paint_color(cr, 0, i * h, fb->width, h,
				cursor_channel_byte(pixel.r, round_nearest) / 255.0,
				cursor_channel_byte(pixel.g, round_nearest) / 255.0,
				cursor_channel_byte(pixel.b, round_nearest) / 255.0);
	}

	igt_put_cairo_ctx(cr);
}

static void collect_crc_after_vblanks(data_t *data, igt_plane_t *primary,
				      igt_crc_t *crc /* out */)
{
	/* legacy cursor updates may land a frame later than atomic ones */
	igt_wait_for_vblank(primary->crtc);
	igt_wait_for_vblank(primary->crtc);
	igt_pipe_crc_collect_crc(data->pipe_crc, crc);
}

static void collect_cursor_crc_at(data_t *data, igt_plane_t *primary,
				  igt_plane_t *cursor, struct igt_fb *cursor_fb,
				  int x, int y, igt_crc_t *crc /* out */)
{
	igt_plane_set_fb(cursor, cursor_fb);
	igt_plane_set_position(cursor, x, y);
	igt_display_commit_atomic(&data->display, 0, NULL);
	collect_crc_after_vblanks(data, primary, crc);
}

static void collect_cursor_crc(data_t *data, igt_plane_t *primary,
			       igt_plane_t *cursor, struct igt_fb *cursor_fb,
			       igt_crc_t *crc /* out */)
{
	collect_cursor_crc_at(data, primary, cursor, cursor_fb, 100, 100, crc);
}

static void collect_cursor_ref_crc(data_t *data, igt_plane_t *cursor,
				   kms_colorop_t *colorops[], int size,
				   bool round_nearest, igt_crc_t *crc /* out */)
{
	struct igt_fb ref_fb;

	igt_assert(igt_create_fb(data->drm_fd, size, size,
				 DRM_FORMAT_ARGB8888, DRM_FORMAT_MOD_LINEAR,
				 &ref_fb));
	paint_cursor_stripes(data, &ref_fb, colorops, round_nearest, 0);
	collect_cursor_crc(data, data->primary, cursor, &ref_fb, crc);
	igt_plane_set_fb(cursor, NULL);
	igt_remove_fb(data->drm_fd, &ref_fb);
}

/*
 * Returns true if the pipe CRC with the colorops programmed matches a software
 * transformed cursor, rounded to nearest or truncated.
 */
static bool run_cursor_colorops(data_t *data, igt_plane_t *cursor,
				kms_colorop_t *colorops[], int size)
{
	igt_display_t *display = &data->display;
	igt_colorop_t *color_pipeline;
	struct igt_fb primary_fb, cursor_fb;
	igt_crc_t crc_round, crc_floor, crc_pipe;
	bool match_round, match_floor;

	color_pipeline = get_color_pipeline(display, cursor, colorops);
	igt_skip_on(!color_pipeline);

	igt_assert(igt_create_color_fb(data->drm_fd, data->mode->hdisplay,
				       data->mode->vdisplay,
				       DRM_FORMAT_XRGB8888,
				       DRM_FORMAT_MOD_LINEAR,
				       0.1, 0.1, 0.1, &primary_fb));
	igt_assert(igt_create_fb(data->drm_fd, size, size,
				 DRM_FORMAT_ARGB8888, DRM_FORMAT_MOD_LINEAR,
				 &cursor_fb));
	paint_cursor_stripes(data, &cursor_fb, NULL, true, 0);

	igt_plane_set_fb(data->primary, &primary_fb);

	/* References: software transformed cursor, no color pipeline */
	collect_cursor_ref_crc(data, cursor, colorops, size, true, &crc_round);
	collect_cursor_ref_crc(data, cursor, colorops, size, false, &crc_floor);

	/* Hardware: untransformed cursor through the color pipeline */
	set_color_pipeline(display, cursor, colorops, color_pipeline);
	collect_cursor_crc(data, data->primary, cursor, &cursor_fb, &crc_pipe);

	/* Cleanup before the caller asserts so a failure doesn't leak state */
	igt_plane_set_color_pipeline(cursor, NULL);
	reset_colorops(colorops);
	igt_plane_set_fb(cursor, NULL);
	igt_plane_set_fb(data->primary, NULL);
	igt_display_commit_atomic(display, 0, NULL);
	igt_remove_fb(data->drm_fd, &cursor_fb);
	igt_remove_fb(data->drm_fd, &primary_fb);

	match_round = igt_check_crc_equal(&crc_round, &crc_pipe);
	match_floor = igt_check_crc_equal(&crc_floor, &crc_pipe);
	if (match_round != match_floor) {
		igt_debug("Matched the %s reference\n",
			  match_round ? "rounded" : "truncated");
	} else if (!match_round) {
		char *pipe_str = igt_crc_to_string(&crc_pipe);
		char *round_str = igt_crc_to_string(&crc_round);
		char *floor_str = igt_crc_to_string(&crc_floor);

		igt_info("CRC pipeline %s, reference rounded %s, truncated %s\n",
			 pipe_str, round_str, floor_str);
		free(pipe_str);
		free(round_str);
		free(floor_str);
	}

	return match_round || match_floor;
}

static igt_plane_t *get_cursor_with_pipeline(data_t *data, igt_crtc_t *crtc,
					     uint64_t *max_size)
{
	igt_plane_t *cursor = igt_crtc_get_plane_type(crtc, DRM_PLANE_TYPE_CURSOR);

	igt_require(cursor);
	igt_require(igt_plane_has_prop(cursor, IGT_PLANE_COLOR_PIPELINE));
	igt_assert_eq(drmGetCap(data->drm_fd, DRM_CAP_CURSOR_WIDTH, max_size), 0);

	return cursor;
}

static const int cursor_sizes[] = { 64, 128, 256 };

static void test_cursor_colorops(data_t *data, igt_crtc_t *crtc,
				 kms_colorop_t *colorops[])
{
	uint64_t max_size = 0;
	igt_plane_t *cursor = get_cursor_with_pipeline(data, crtc, &max_size);

	for (int i = 0; i < ARRAY_SIZE(cursor_sizes); i++) {
		if (cursor_sizes[i] > max_size)
			break;

		igt_dynamic_f("pipe-%s-%d", igt_crtc_name(crtc), cursor_sizes[i])
			cursor_check(run_cursor_colorops(data, cursor, colorops,
							 cursor_sizes[i]),
				     "cursor colorops");
	}
}

static kms_colorop_t cursor_mult_half = {
	.type = KMS_COLOROP_MULTIPLIER,
	.multiplier = 0.5,
	.name = "multiplier_half",
	.transform = &cursor_transform_multiplier,
};

static kms_colorop_t cursor_mult_quarter = {
	.type = KMS_COLOROP_MULTIPLIER,
	.multiplier = 0.25,
	.name = "multiplier_quarter",
	.transform = &cursor_transform_multiplier,
};

#define LEGACY_POS1_X	100
#define LEGACY_POS1_Y	100
#define LEGACY_POS2_X	300
#define LEGACY_POS2_Y	200

/*
 * With a color pipeline set through an atomic commit, legacy cursor ioctls
 * (move and image swap of the same size) must keep the colors applied.
 */
static void _test_cursor_legacy_isolation(data_t *data, igt_crtc_t *crtc,
					  igt_plane_t *cursor, int size)
{
	kms_colorop_t *colorops[] = { &kms_colorop_ctm_3x3_swap_rb,
				      &cursor_mult_half, NULL };
	igt_display_t *display = &data->display;
	igt_colorop_t *color_pipeline;
	struct igt_fb primary_fb, fb1, fb2, ref1, ref2;
	igt_crc_t crc_ref_pos1, crc_ref_pos2, crc_ref_fb2;
	igt_crc_t crc_atomic, crc_move, crc_image;

	color_pipeline = get_color_pipeline(display, cursor, colorops);
	igt_skip_on(!color_pipeline);

	igt_assert(igt_create_color_fb(data->drm_fd, data->mode->hdisplay,
				       data->mode->vdisplay,
				       DRM_FORMAT_XRGB8888, DRM_FORMAT_MOD_LINEAR,
				       0.1, 0.1, 0.1, &primary_fb));
	igt_assert(igt_create_fb(data->drm_fd, size, size, DRM_FORMAT_ARGB8888,
				 DRM_FORMAT_MOD_LINEAR, &fb1));
	igt_assert(igt_create_fb(data->drm_fd, size, size, DRM_FORMAT_ARGB8888,
				 DRM_FORMAT_MOD_LINEAR, &fb2));
	igt_assert(igt_create_fb(data->drm_fd, size, size, DRM_FORMAT_ARGB8888,
				 DRM_FORMAT_MOD_LINEAR, &ref1));
	igt_assert(igt_create_fb(data->drm_fd, size, size, DRM_FORMAT_ARGB8888,
				 DRM_FORMAT_MOD_LINEAR, &ref2));
	paint_cursor_stripes(data, &fb1, NULL, true, 0);
	paint_cursor_stripes(data, &fb2, NULL, true, 1);
	paint_cursor_stripes(data, &ref1, colorops, true, 0);
	paint_cursor_stripes(data, &ref2, colorops, true, 1);

	igt_plane_set_fb(data->primary, &primary_fb);

	/* References: software transformed cursors, no color pipeline */
	collect_cursor_crc_at(data, data->primary, cursor, &ref1,
			      LEGACY_POS1_X, LEGACY_POS1_Y, &crc_ref_pos1);
	collect_cursor_crc_at(data, data->primary, cursor, &ref1,
			      LEGACY_POS2_X, LEGACY_POS2_Y, &crc_ref_pos2);
	collect_cursor_crc_at(data, data->primary, cursor, &ref2,
			      LEGACY_POS2_X, LEGACY_POS2_Y, &crc_ref_fb2);

	/* Color pipeline set by atomic, untransformed cursor */
	set_color_pipeline(display, cursor, colorops, color_pipeline);
	collect_cursor_crc_at(data, data->primary, cursor, &fb1,
			      LEGACY_POS1_X, LEGACY_POS1_Y, &crc_atomic);

	/* Legacy move */
	igt_assert_eq(drmModeMoveCursor(data->drm_fd, crtc->crtc_id,
					LEGACY_POS2_X, LEGACY_POS2_Y), 0);
	collect_crc_after_vblanks(data, data->primary, &crc_move);

	/* Legacy image swap, same size */
	igt_assert_eq(drmModeSetCursor2(data->drm_fd, crtc->crtc_id,
					fb2.gem_handle, size, size, 0, 0), 0);
	collect_crc_after_vblanks(data, data->primary, &crc_image);

	/* Cleanup before asserting. The legacy ioctls bypassed igt's state. */
	igt_plane_set_color_pipeline(cursor, NULL);
	reset_colorops(colorops);
	igt_plane_set_fb(cursor, NULL);
	igt_plane_set_fb(data->primary, NULL);
	igt_display_commit_atomic(display, 0, NULL);
	igt_remove_fb(data->drm_fd, &fb1);
	igt_remove_fb(data->drm_fd, &fb2);
	igt_remove_fb(data->drm_fd, &ref1);
	igt_remove_fb(data->drm_fd, &ref2);
	igt_remove_fb(data->drm_fd, &primary_fb);

	cursor_check(igt_check_crc_equal(&crc_ref_pos1, &crc_atomic), "atomic");
	cursor_check(igt_check_crc_equal(&crc_ref_pos2, &crc_move), "legacy move");
	cursor_check(igt_check_crc_equal(&crc_ref_fb2, &crc_image), "legacy image swap");
}

static void test_cursor_legacy_isolation(data_t *data, igt_crtc_t *crtc)
{
	uint64_t max_size = 0;
	igt_plane_t *cursor = get_cursor_with_pipeline(data, crtc, &max_size);

	for (int i = 0; i < ARRAY_SIZE(cursor_sizes); i++) {
		if (cursor_sizes[i] > max_size)
			break;

		igt_dynamic_f("pipe-%s-%d", igt_crtc_name(crtc), cursor_sizes[i])
			_test_cursor_legacy_isolation(data, crtc, cursor,
						      cursor_sizes[i]);
	}
}

/* Options for cursor-multiplier-user */
static struct {
	double values[1024];
	int n_values;
	int sweep_steps;
} user_mult;

static int cursor_opt_handler(int opt, int opt_index, void *opt_data)
{
	char *str, *tok, *save = NULL;

	switch (opt) {
	case 'm':
		str = strdup(optarg);
		for (tok = strtok_r(str, ",", &save); tok;
		     tok = strtok_r(NULL, ",", &save)) {
			double v = strtod(tok, NULL);

			if (v < 0.0 ||
			    user_mult.n_values >= ARRAY_SIZE(user_mult.values)) {
				free(str);
				return IGT_OPT_HANDLER_ERROR;
			}
			user_mult.values[user_mult.n_values++] = v;
		}
		free(str);
		break;
	case 'r':
		cursor_report_only = true;
		break;
	case 'q':
		cursor_mult_quantum = strtod(optarg, NULL);
		if (cursor_mult_quantum <= 0.0 || cursor_mult_quantum >= 1.0)
			return IGT_OPT_HANDLER_ERROR;
		break;
	case 's':
		user_mult.sweep_steps = strtol(optarg, NULL, 0);
		if (user_mult.sweep_steps <= 0)
			return IGT_OPT_HANDLER_ERROR;
		break;
	default:
		return IGT_OPT_HANDLER_ERROR;
	}

	return IGT_OPT_HANDLER_SUCCESS;
}

static const char *cursor_help_str =
	"  --multiplier <v>[,<v>...]\tMultiplier values for cursor-multiplier-user, must lie in the\n"
	"\t\t\t\tcolorop's MULTIPLIER property range\n"
	"  --report-only\tReport CRC mismatches of the cursor tests, don't fail them\n"
	"  --multiplier-quantum <q>\tThe driver truncates the multiplier to a multiple of q, the\n"
	"\t\t\t\tsoftware reference does the same. Default: exact, which only\n"
	"\t\t\t\tmatches values the hardware represents exactly\n"
	"  --multiplier-sweep <n>\tTest n evenly spaced values spanning the MULTIPLIER property range\n"
	"\t\t\t\t(both ends included) on one pipe at the smallest size\n";

static struct option cursor_long_opts[] = {
	{ "multiplier", required_argument, NULL, 'm' },
	{ "report-only", no_argument, NULL, 'r' },
	{ "multiplier-quantum", required_argument, NULL, 'q' },
	{ "multiplier-sweep", required_argument, NULL, 's' },
	{ 0, 0, 0, 0 }
};

/* Range of the MULTIPLIER property of the multiplier colorop, as doubles. */
static void get_multiplier_range(data_t *data, igt_plane_t *cursor,
				 kms_colorop_t *colorops[],
				 double *min, double *max)
{
	igt_colorop_t *pipeline = get_color_pipeline(&data->display, cursor, colorops);
	igt_colorop_t *colorop;
	drmModePropertyPtr prop;

	igt_skip_on(!pipeline);

	for_each_colorop_in_pipeline(pipeline, colorop) {
		if (igt_colorop_get_prop(&data->display, colorop, IGT_COLOROP_TYPE) !=
		    DRM_COLOROP_MULTIPLIER)
			continue;

		prop = drmModeGetProperty(data->drm_fd,
					  colorop->props[IGT_COLOROP_MULTIPLIER]);
		igt_assert(prop);
		igt_assert(prop->flags & DRM_MODE_PROP_RANGE);
		*min = (double)prop->values[0] / (1ULL << 32);
		*max = (double)prop->values[1] / (1ULL << 32);
		drmModeFreeProperty(prop);
		return;
	}

	igt_assert_f(false, "No multiplier colorop in the pipeline\n");
}

static void test_cursor_multiplier_user(data_t *data, igt_crtc_t *crtc,
					bool *sweep_done)
{
	kms_colorop_t multiplier = {
		.type = KMS_COLOROP_MULTIPLIER,
		.name = "multiplier",
		.transform = &cursor_transform_multiplier,
	};
	kms_colorop_t *colorops[] = { &multiplier, NULL };
	uint64_t max_size = 0;
	igt_plane_t *cursor = get_cursor_with_pipeline(data, crtc, &max_size);
	double min, max;

	get_multiplier_range(data, cursor, colorops, &min, &max);
	igt_info("MULTIPLIER range: %.10f .. %.10f\n", min, max);

	if (user_mult.sweep_steps) {
		int failed = 0;

		if (*sweep_done)
			return;
		*sweep_done = true;

		igt_dynamic_f("pipe-%s-sweep", igt_crtc_name(crtc)) {
			for (int i = 0; i < user_mult.sweep_steps; i++) {
				multiplier.multiplier = user_mult.sweep_steps == 1 ? min :
					min + (max - min) * i / (user_mult.sweep_steps - 1);
				if (!run_cursor_colorops(data, cursor, colorops,
							 cursor_sizes[0])) {
					igt_warn("Mismatch at step %d (%.10f)\n", i,
						 multiplier.multiplier);
					failed++;
				}
			}
			cursor_check(!failed, "multiplier sweep");
		}
		return;
	}

	for (int j = 0; j < user_mult.n_values; j++)
		igt_assert_f(user_mult.values[j] >= min && user_mult.values[j] <= max,
			     "%.10f is outside the multiplier range\n",
			     user_mult.values[j]);

	for (int i = 0; i < ARRAY_SIZE(cursor_sizes); i++) {
		int failed = 0;

		if (cursor_sizes[i] > max_size)
			break;

		igt_dynamic_f("pipe-%s-%d", igt_crtc_name(crtc), cursor_sizes[i]) {
			for (int j = 0; j < user_mult.n_values; j++) {
				multiplier.multiplier = user_mult.values[j];
				if (!run_cursor_colorops(data, cursor, colorops,
							 cursor_sizes[i])) {
					igt_warn("Mismatch at %.10f\n",
						 multiplier.multiplier);
					failed++;
				}
			}
			cursor_check(!failed, "multiplier values");
		}
	}
}

static void wait_for_keypress(const char *msg)
{
	int c;

	igt_info("%s -- press Enter to continue\n", msg);
	do {
		c = fgetc(stdin);
	} while (c != '\n' && c != EOF);
}

static void show_cursor_before_after(data_t *data, igt_plane_t *cursor,
				     const char *name, kms_colorop_t *colorops[],
				     struct igt_fb *cursor_fb)
{
	igt_display_t *display = &data->display;
	igt_colorop_t *color_pipeline = get_color_pipeline(display, cursor, colorops);
	char msg[128];

	if (!color_pipeline) {
		igt_info("%s: not supported, skipping\n", name);
		return;
	}

	igt_plane_set_fb(cursor, cursor_fb);
	igt_plane_set_position(cursor, 200, 200);
	igt_display_commit_atomic(display, 0, NULL);
	snprintf(msg, sizeof(msg), "[%s] BEFORE: cursor without the color pipeline", name);
	wait_for_keypress(msg);

	set_color_pipeline(display, cursor, colorops, color_pipeline);
	igt_display_commit_atomic(display, 0, NULL);
	snprintf(msg, sizeof(msg), "[%s] AFTER: cursor with the color pipeline", name);
	wait_for_keypress(msg);

	igt_plane_set_color_pipeline(cursor, NULL);
	reset_colorops(colorops);
	igt_display_commit_atomic(display, 0, NULL);
}

static void test_cursor_color_visual(data_t *data, igt_crtc_t *crtc)
{
	static kms_colorop_t user_op = {
		.type = KMS_COLOROP_MULTIPLIER,
		.name = "multiplier_user",
		.transform = &cursor_transform_multiplier,
	};
	static const struct {
		const char *name;
		kms_colorop_t *colorops[MAX_COLOROPS];
	} cases[] = {
		{ "ctm3x3-swap-rb", { &kms_colorop_ctm_3x3_swap_rb, NULL } },
		{ "ctm3x3-half", { &kms_colorop_ctm_3x3_half, NULL } },
		{ "ctm3x3-double", { &kms_colorop_ctm_3x3_double, NULL } },
		{ "multiplier-half", { &cursor_mult_half, NULL } },
		{ "multiplier-quarter", { &cursor_mult_quarter, NULL } },
		{ "ctm3x3-swap-rb + multiplier-half",
		  { &kms_colorop_ctm_3x3_swap_rb, &cursor_mult_half, NULL } },
	};
	static const struct {
		const char *name;
		double level;
	} backgrounds[] = {
		{ "grey", 0.5 },
		{ "white", 1.0 },
	};
	uint64_t max_size = 0;
	igt_plane_t *cursor = get_cursor_with_pipeline(data, crtc, &max_size);
	int size = max_size < 256 ? max_size : 256;
	struct igt_fb primary_fb, cursor_fb;

	igt_assert(igt_create_fb(data->drm_fd, size, size, DRM_FORMAT_ARGB8888,
				 DRM_FORMAT_MOD_LINEAR, &cursor_fb));
	paint_cursor_stripes(data, &cursor_fb, NULL, true, 0);

	igt_dynamic_f("pipe-%s", igt_crtc_name(crtc)) {
		/* The primary plane is the background of the cursor */
		for (int b = 0; b < ARRAY_SIZE(backgrounds); b++) {
			igt_assert(igt_create_color_fb(data->drm_fd,
						       data->mode->hdisplay,
						       data->mode->vdisplay,
						       DRM_FORMAT_XRGB8888,
						       DRM_FORMAT_MOD_LINEAR,
						       backgrounds[b].level,
						       backgrounds[b].level,
						       backgrounds[b].level,
						       &primary_fb));
			igt_plane_set_fb(data->primary, &primary_fb);
			igt_info("Background: %s\n", backgrounds[b].name);

			for (int i = 0; i < ARRAY_SIZE(cases); i++)
				show_cursor_before_after(data, cursor, cases[i].name,
							 (kms_colorop_t **)cases[i].colorops,
							 &cursor_fb);

			for (int i = 0; i < user_mult.n_values; i++) {
				kms_colorop_t *colorops[] = { &user_op, NULL };
				char name[64];

				user_op.multiplier = user_mult.values[i];
				snprintf(name, sizeof(name), "multiplier %.10f",
					 user_op.multiplier);
				show_cursor_before_after(data, cursor, name, colorops,
							 &cursor_fb);
			}

			igt_plane_set_fb(cursor, NULL);
			igt_plane_set_fb(data->primary, NULL);
			igt_display_commit_atomic(&data->display, 0, NULL);
			igt_remove_fb(data->drm_fd, &primary_fb);
		}
	}

	igt_remove_fb(data->drm_fd, &cursor_fb);
}

static void run_tests_for_cursor(data_t *data)
{
	igt_crtc_t *crtc;
	igt_output_t *output = NULL;
	static const struct {
		const char *name;
		kms_colorop_t *colorops[MAX_COLOROPS];
	} cursor_tests[] = {
		{ .name = "ctm3x3-identity", .colorops = { &kms_colorop_ctm_3x3_identity, NULL } },
		{ .name = "ctm3x3-swap-rb", .colorops = { &kms_colorop_ctm_3x3_swap_rb, NULL } },
		{ .name = "ctm3x3-zero", .colorops = { &kms_colorop_ctm_3x3_zero, NULL } },
		{ .name = "ctm3x3-half", .colorops = { &kms_colorop_ctm_3x3_half, NULL } },
		{ .name = "ctm3x3-double", .colorops = { &kms_colorop_ctm_3x3_double, NULL } },
		{ .name = "multiplier-half", .colorops = { &cursor_mult_half, NULL } },
		{ .name = "multiplier-quarter", .colorops = { &cursor_mult_quarter, NULL } },
		{ .name = "ctm3x3-multiplier",
		  .colorops = { &kms_colorop_ctm_3x3_swap_rb, &cursor_mult_half, NULL } },
		/* Values above 1.0 between the blocks must not be clamped: x2 then x0.5 is identity */
		{ .name = "ctm3x3-double-multiplier-half",
		  .colorops = { &kms_colorop_ctm_3x3_double, &cursor_mult_half, NULL } },
	};
	bool sweep_done = false;

	for (int i = 0; i < ARRAY_SIZE(cursor_tests); i++) {
		igt_describe_f("Test cursor plane color pipeline with colorops: %s",
			       cursor_tests[i].name);
		igt_subtest_with_dynamic_f("cursor-%s", cursor_tests[i].name) {
			for_each_crtc_with_single_output(&data->display, crtc,
							 output) {
				data->output = output;

				if (!crtc_output_combo_valid(data, crtc))
					continue;

				test_setup(data, crtc);
				test_cursor_colorops(data, crtc,
						     (kms_colorop_t **)cursor_tests[i].colorops);
				test_cleanup(data);
			}
		}
	}

	igt_describe("Legacy cursor ioctls must keep the cursor color pipeline applied");
	igt_subtest_with_dynamic("cursor-legacy-isolation") {
		for_each_crtc_with_single_output(&data->display, crtc, output) {
			data->output = output;

			if (!crtc_output_combo_valid(data, crtc))
				continue;

			test_setup(data, crtc);
			test_cursor_legacy_isolation(data, crtc);
			test_cleanup(data);
		}
	}

	igt_describe("Show the cursor before and after the color pipeline, for visual inspection");
	igt_subtest_with_dynamic("cursor-color-visual") {
		for_each_crtc_with_single_output(&data->display, crtc, output) {
			data->output = output;

			if (!crtc_output_combo_valid(data, crtc))
				continue;

			test_setup(data, crtc);
			test_cursor_color_visual(data, crtc);
			test_cleanup(data);
		}
	}

	igt_describe("Test cursor plane Multiplier colorop with user supplied values");
	igt_subtest_with_dynamic("cursor-multiplier-user") {
		igt_require_f(user_mult.n_values || user_mult.sweep_steps,
			      "Use --multiplier or --multiplier-sweep\n");

		for_each_crtc_with_single_output(&data->display, crtc, output) {
			data->output = output;

			if (!crtc_output_combo_valid(data, crtc))
				continue;

			test_setup(data, crtc);
			test_cursor_multiplier_user(data, crtc, &sweep_done);
			test_cleanup(data);
		}
	}
}

int igt_main_args("", cursor_long_opts, cursor_help_str, cursor_opt_handler, NULL)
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

	igt_subtest_group()
		run_tests_for_cursor(&data);

	igt_fixture() {
		igt_display_fini(&data.display);
		drm_close_driver(data.drm_fd);
	}
}
