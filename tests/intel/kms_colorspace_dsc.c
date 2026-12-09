/*
 * Copyright © 2024 Intel Corporation
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE COPYRIGHT HOLDER(S) OR AUTHOR(S) BE LIABLE FOR ANY CLAIM, DAMAGES OR
 * OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
 * ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR
 * OTHER DEALINGS IN THE SOFTWARE.
 */

/**
 * TEST: kms colorspace dsc
 * Category: Display
 * Description: Test setting BT2020_RGB colorspace combined with DSC force
 *              enable and disable on a DP connector.
 * Driver requirement: i915, xe
 */

#include "igt.h"
#include "igt_dsc.h"

/**
 * SUBTEST: colorspace-with-dsc
 * Description: Draw a color pattern, set colorspace to BT2020_RGB (9), commit,
 *              then force-enable DSC and commit, then force-disable DSC and commit.
 */

IGT_TEST_DESCRIPTION("Test BT2020_RGB colorspace with DSC force enable/disable on DP");

/* DRM_MODE_COLORIMETRY_BT2020_RGB = 9, from drm_connector.h */
#define COLORIMETRY_BT2020_RGB	9

typedef struct {
	int drm_fd;
	igt_display_t display;
	igt_plane_t *primary;
	igt_output_t *output;
	igt_crtc_t *crtc;
	igt_fb_t fb;
	drmModeModeInfo *mode;
	int w, h;
} data_t;

static void test_fini(data_t *data)
{
	igt_plane_set_fb(data->primary, NULL);
	igt_output_set_crtc(data->output, NULL);
	igt_remove_fb(data->drm_fd, &data->fb);
	igt_display_commit2(&data->display, COMMIT_ATOMIC);
}

/*
 * Set the "Colorspace" connector property using the legacy property-set ioctl.
 * For atomic drivers this is promoted to a full atomic commit internally by
 * the kernel, so the modeset required by colorspace changes happens correctly.
 */
static void set_colorspace(data_t *data, uint64_t colorspace)
{
	uint32_t prop_id;
	uint64_t cur_val;
	bool found;

	found = kmstest_get_property(data->drm_fd,
				     data->output->config.connector->connector_id,
				     DRM_MODE_OBJECT_CONNECTOR,
				     "Colorspace", &prop_id, &cur_val, NULL);
	igt_require_f(found, "Connector %s does not expose Colorspace property\n",
		      data->output->name);

	igt_assert_eq(drmModeConnectorSetProperty(data->drm_fd,
						  data->output->config.connector->connector_id,
						  prop_id, colorspace), 0);
}

static void run_test(data_t *data)
{
	igt_display_t *display = &data->display;

	data->mode = igt_output_get_mode(data->output);
	igt_assert(data->mode);

	data->w = data->mode->hdisplay;
	data->h = data->mode->vdisplay;

	/* Create a colour test pattern framebuffer */
	igt_assert(igt_create_pattern_fb(data->drm_fd,
					 data->w, data->h,
					 DRM_FORMAT_XRGB8888,
					 DRM_FORMAT_MOD_LINEAR,
					 &data->fb));

	igt_plane_set_fb(data->primary, &data->fb);
	igt_plane_set_size(data->primary, data->w, data->h);

	/* Step 1: initial modeset – colour pattern on screen */
	igt_display_commit2(display, COMMIT_ATOMIC);
	igt_debug("Step 1: colour pattern displayed\n");

	/* Step 2: set colorspace to BT2020_RGB (9) and commit */
	set_colorspace(data, COLORIMETRY_BT2020_RGB);
	igt_debug("Step 2: colorspace set to BT2020_RGB (9)\n");

	/* Step 3: force-enable DSC via debugfs, then trigger re-modeset */
	igt_require_f(igt_is_dsc_supported_by_sink(data->drm_fd, data->output->name),
		      "DSC not supported by sink %s\n", data->output->name);

	igt_force_dsc_enable(data->drm_fd, data->output->name);
	igt_assert_f(igt_is_force_dsc_enabled(data->drm_fd, data->output->name),
		     "Failed to force-enable DSC on %s\n", data->output->name);

	/*
	 * Mark the plane as changed to make igt_display include it in the next
	 * atomic req, triggering the modeset that picks up the DSC debugfs flag.
	 */
	igt_plane_set_fb(data->primary, &data->fb);
	igt_display_commit2(display, COMMIT_ATOMIC);
	igt_debug("Step 3: DSC force-enabled and modeset committed\n");

	igt_assert_f(igt_is_dsc_enabled(data->drm_fd, data->output->name),
		     "DSC is not active after force-enable on %s\n",
		     data->output->name);

	/* Step 4: force-disable DSC via debugfs, then trigger re-modeset */
	igt_force_dsc_disable(data->drm_fd, data->output->name);
	igt_assert_f(igt_is_force_dsc_disabled(data->drm_fd, data->output->name),
		     "Failed to force-disable DSC on %s\n", data->output->name);

	igt_plane_set_fb(data->primary, &data->fb);
	igt_display_commit2(display, COMMIT_ATOMIC);
	igt_debug("Step 4: DSC force-disabled and modeset committed\n");

	igt_assert_f(!igt_is_dsc_enabled(data->drm_fd, data->output->name),
		     "DSC is still active after force-disable on %s\n",
		     data->output->name);

	/* Restore default colorspace */
	set_colorspace(data, 0 /* DRM_MODE_COLORIMETRY_DEFAULT */);
}

igt_main
{
	data_t data = {};

	igt_fixture {
		data.drm_fd = drm_open_driver_master(DRIVER_INTEL | DRIVER_XE);
		igt_require(data.drm_fd >= 0);

		kmstest_set_vt_graphics_mode();
		igt_display_require(&data.display, data.drm_fd);
		igt_display_require_output(&data.display);

		igt_require_f(igt_is_dsc_supported_by_source(data.drm_fd),
			      "DSC not supported by source\n");
	}

	igt_describe("Draw colour pattern, set BT2020_RGB colorspace, "
		     "force-enable DSC, then force-disable DSC.");
	igt_subtest_with_dynamic("colorspace-with-dsc") {
		igt_output_t *output;
		igt_crtc_t *crtc;

		for_each_connected_output(&data.display, output) {
			/* Only DP/eDP connectors expose a Colorspace property */
			if (output->config.connector->connector_type !=
			    DRM_MODE_CONNECTOR_DisplayPort &&
			    output->config.connector->connector_type !=
			    DRM_MODE_CONNECTOR_eDP)
				continue;

			if (!igt_is_dsc_supported_by_sink(data.drm_fd, output->name))
				continue;

			for_each_crtc(&data.display, crtc) {
				igt_output_set_crtc(output, crtc);
				if (!intel_pipe_output_combo_valid(&data.display)) {
					igt_output_set_crtc(output, NULL);
					continue;
				}

				data.output = output;
				data.crtc = crtc;
				data.primary = igt_output_get_plane_type(output,
							DRM_PLANE_TYPE_PRIMARY);

				igt_dynamic_f("pipe-%s-%s",
					      igt_crtc_name(crtc), output->name)
					run_test(&data);

				test_fini(&data);
				break; /* one pipe per output is enough */
			}
		}
	}

	igt_fixture {
		igt_display_fini(&data.display);
		drm_close_driver(data.drm_fd);
	}
}
