// SPDX-License-Identifier: MIT
/*
 * Copyright © 2026 Intel Corporation
 */

/**
 * TEST: kms dp audio bw
 * Category: Display
 * Description: Validate DisplayPort audio bandwidth constraints by injecting
 *              EDIDs with all sample rates declared and observing which rates
 *              (and channel counts) the driver exposes via ELD under varying
 *              BPC / channel / hblank configurations.
 * Driver requirement: i915, xe
 * Mega feature: Display Audio
 */

#include "config.h"

#include <string.h>

#include "igt.h"
#include "igt_edid.h"
#include "igt_eld.h"
#include "igt_aux.h"
#include "igt_dp.h"

/**
 * SUBTEST: audio-bw-hblank160
 * Description: Validate DP audio bandwidth with 160-pixel horizontal
 *              blanking across BPC and channel combinations.
 *
 * SUBTEST: audio-bw-hblank48
 * Description: Validate DP audio bandwidth with 48-pixel horizontal
 *              blanking across BPC and channel combinations, including the
 *              case where no channel count fits at the sink's advertised
 *              maximum and the SAD is rewritten down to stereo.
 *
 * SUBTEST: suspend-%s-audio-recovery
 * Description: Validate audio state restoration after %arg[1] with
 *              constrained hblank=48 and 6bpc.
 *
 * arg[1]:
 *
 * @mem: Suspend to memory, respecting the system's mem_sleep default
 * @disk: Suspend to disk (hibernate)
 *
 * SUBTEST: dpms-audio-recovery
 * Description: Validate audio state restoration after a DPMS off/on cycle
 *              with constrained hblank=48 and 6bpc.
 */

IGT_TEST_DESCRIPTION("Validate DisplayPort audio bandwidth constraints. "
		      "EDIDs declare all sample rates (32k-192k) at a high "
		      "channel count; the test observes which rates and "
		      "channel counts survive in the ELD under constrained "
		      "hblank timings.");

typedef struct {
	int drm_fd;
	uint32_t devid;
	igt_display_t display;
	igt_output_t *output;
	igt_crtc_t *crtc;
	struct igt_fb fb;
} data_t;

/* All sample rates declared in the EDID SAD */
#define ALL_SAMPLE_RATES (CEA_SAD_SAMPLING_RATE_32KHZ | \
			  CEA_SAD_SAMPLING_RATE_44KHZ | \
			  CEA_SAD_SAMPLING_RATE_48KHZ | \
			  CEA_SAD_SAMPLING_RATE_88KHZ | \
			  CEA_SAD_SAMPLING_RATE_96KHZ | \
			  CEA_SAD_SAMPLING_RATE_176KHZ | \
			  CEA_SAD_SAMPLING_RATE_192KHZ)

struct rate_info {
	unsigned int flag;
	const char *name;
	int freq_hz;
};

static const struct rate_info rate_table[] = {
	{ CEA_SAD_SAMPLING_RATE_32KHZ,  "32k",   32000 },
	{ CEA_SAD_SAMPLING_RATE_44KHZ,  "44.1k", 44100 },
	{ CEA_SAD_SAMPLING_RATE_48KHZ,  "48k",   48000 },
	{ CEA_SAD_SAMPLING_RATE_88KHZ,  "88.2k", 88200 },
	{ CEA_SAD_SAMPLING_RATE_96KHZ,  "96k",   96000 },
	{ CEA_SAD_SAMPLING_RATE_176KHZ, "176.4k", 176400 },
	{ CEA_SAD_SAMPLING_RATE_192KHZ, "192k",  192000 },
};

/*
 * The driver only implements the "DP 8b/10b: Pixel TG + New Audio Interface"
 * calculation (Bspec 68944), which is the default from display version 40.
 * Everything else - UHBR, MST, older display versions - is left unmanaged, so
 * this test is restricted to the one configuration the driver actually
 * prunes for.
 */
#define MIN_DISPLAY_VER		40
#define UHBR_LINK_RATE_KBPS	10000000

static const int bpc_values[] = { 6, 8, 10 };
static const int channel_values[] = { 2, 8 };

/* Matches the driver's DP_AUDIO_HBLANK_BYTES_AVAIL_OVERHEAD. */
#define HBLANK_BYTES_AVAIL_OVERHEAD	20

/*
 * 1920x1080@60Hz, hblank=160 (relaxed baseline).
 * Enough hblank for audio at any BPC/channel combination tested here.
 */
static const drmModeModeInfo mode_1080p_hblank160 = {
	.clock = 148500,
	.hdisplay = 1920,
	.hsync_start = 1968,
	.hsync_end = 2000,
	.htotal = 2080,		/* hblank = 160 */
	.vdisplay = 1080,
	.vsync_start = 1097,
	.vsync_end = 1105,
	.vtotal = 1111,
	.vrefresh = 60,
	.flags = DRM_MODE_FLAG_PHSYNC | DRM_MODE_FLAG_NVSYNC,
	.type = DRM_MODE_TYPE_DRIVER,
	.name = "1920x1080",
};

/*
 * 1920x1080@60Hz, hblank=48 (constrained).
 * Tight enough that 6bpc/8-channel finds nothing that fits at any channel
 * count above stereo, exercising the channel count step-down.
 */
static const drmModeModeInfo mode_1080p_hblank48 = {
	.clock = 131187,
	.hdisplay = 1920,
	.hsync_start = 1928,
	.hsync_end = 1944,
	.htotal = 1968,		/* hblank = 48 */
	.vdisplay = 1080,
	.vsync_start = 1097,
	.vsync_end = 1105,
	.vtotal = 1111,
	.vrefresh = 60,
	.flags = DRM_MODE_FLAG_PHSYNC | DRM_MODE_FLAG_NVSYNC,
	.type = DRM_MODE_TYPE_DRIVER,
	.name = "1920x1080",
};

static void rates_to_str(unsigned int rates, char *buf, size_t len)
{
	int pos = 0;

	buf[0] = '\0';
	for (int i = 0; i < ARRAY_SIZE(rate_table); i++) {
		if (!(rates & rate_table[i].flag))
			continue;
		if (pos > 0)
			pos += snprintf(buf + pos, len - pos, ",");
		pos += snprintf(buf + pos, len - pos, "%s", rate_table[i].name);
	}
	if (pos == 0)
		snprintf(buf, len, "none");
}

static int hblank_of(const drmModeModeInfo *mode)
{
	return mode->htotal - mode->hdisplay;
}

/*
 * Bytes available for audio in hblank.
 *
 * The driver computes this as hblank_slots * lane_count, where hblank_slots
 * folds in the transcoder M/N ratio (data_m/data_n) and the port clock. That
 * ratio is set up so that it exactly cancels the link clock and lane count
 * out of the result, leaving hblank_bytes_available = hblank * bpp / 8 minus
 * the fixed overhead - independent of link rate and lane count.
 *
 * This ignores the small (sub-percent, for a plain non-DSC/non-FEC/non-SSC
 * link) bandwidth-allocation overhead folded into the driver's data_m via
 * intel_dp_effective_data_rate(), and the M/N rational reduction's rounding.
 * The hblank/bpc combinations below keep a wide enough margin from every
 * required-bytes threshold to absorb that.
 */
static int dp_hblank_bytes_available(const drmModeModeInfo *mode, int bpc)
{
	int hblank = hblank_of(mode);
	int bpp = bpc * 3;
	int avail = (hblank * bpp) / 8 - HBLANK_BYTES_AVAIL_OVERHEAD;

	return avail > 0 ? avail : 0;
}

/* Bytes required per line for a given audio rate and channel count. */
static int dp_hblank_bytes_required(const drmModeModeInfo *mode, int freq_hz,
				    int channels)
{
	long long clock_hz = (long long)mode->clock * 1000;
	int samples_per_line = (freq_hz * mode->htotal + clock_hz - 1) / clock_hz + 1;

	if (channels > 2)
		return (samples_per_line * 10 + 4) * 4;
	else
		return (((samples_per_line + 1) / 2) * 5 + 4) * 4;
}

/*
 * Reproduce the driver's channel-count step-down: starting from the SAD's
 * advertised channel count, try progressively fewer channels until some
 * sample rate fits, matching intel_audio_dp_eld_compute_config().
 */
static unsigned int expected_eld_rates(const drmModeModeInfo *mode, int avail,
				       int max_channels, int *out_channels)
{
	int channels;

	for (channels = max_channels; channels >= 1; channels--) {
		unsigned int mask = 0;

		for (int i = 0; i < ARRAY_SIZE(rate_table); i++) {
			int req = dp_hblank_bytes_required(mode, rate_table[i].freq_hz,
							   channels);

			if (avail > req)
				mask |= rate_table[i].flag;
		}

		if (mask) {
			*out_channels = channels;
			return mask;
		}
	}

	*out_channels = 0;
	return 0;
}

static igt_output_t *find_dp_output(igt_display_t *display)
{
	igt_output_t *output;

	for_each_connected_output(display, output) {
		drmModeConnector *c = output->config.connector;

		if (c->connector_type != DRM_MODE_CONNECTOR_DisplayPort)
			continue;

		/* MST maps to the symbol timing generator variant, unimplemented. */
		if (output->config.connector_path)
			continue;

		return output;
	}

	return NULL;
}

/*
 * Build a CEA EDID declaring all 7 sample rates in a single SAD at the given
 * channel count. No HDMI VSDB: DP bpc comes from the max bpc property and
 * link negotiation, not EDID deep-color flags.
 */
static const struct edid *
build_edid(int audio_channels)
{
	static unsigned char raw_edid[2 * EDID_BLOCK_SIZE];
	struct edid *edid;
	struct edid_ext *ext;
	struct edid_cea *cea;
	struct edid_cea_data_block *block;
	struct cea_sad sad;
	struct cea_speaker_alloc speakers;
	size_t offset = 0;

	memset(raw_edid, 0, sizeof(raw_edid));
	edid = (struct edid *)raw_edid;
	memcpy(edid, igt_kms_get_base_edid(), sizeof(struct edid));
	edid->extensions_len = 1;

	ext = &edid->extensions[0];
	cea = &ext->data.cea;

	cea_sad_init_pcm(&sad, audio_channels, ALL_SAMPLE_RATES,
			 CEA_SAD_SAMPLE_SIZE_16 | CEA_SAD_SAMPLE_SIZE_24);
	block = (struct edid_cea_data_block *)&cea->data[offset];
	offset += edid_cea_data_block_set_sad(block, &sad, 1);

	memset(&speakers, 0, sizeof(speakers));
	speakers.speakers = CEA_SPEAKER_FRONT_LEFT_RIGHT;
	if (audio_channels == 8)
		speakers.speakers |= CEA_SPEAKER_FRONT_CENTER |
					 CEA_SPEAKER_LFE |
					 CEA_SPEAKER_REAR_LEFT_RIGHT |
					 CEA_SPEAKER_REAR_LEFT_RIGHT_CENTER;
	block = (struct edid_cea_data_block *)&cea->data[offset];
	offset += edid_cea_data_block_set_speaker_alloc(block, &speakers);

	edid_ext_set_cea(ext, offset, 0,
			 EDID_CEA_BASIC_AUDIO | EDID_CEA_UNDERSCAN |
			 EDID_CEA_YCBCR444 | EDID_CEA_YCBCR422);
	edid_update_checksum(edid);

	return edid;
}

static void force_edid_and_connector(data_t *data, const struct edid *edid)
{
	kmstest_force_edid(data->drm_fd, data->output->config.connector, edid);
	igt_skip_on_f(!kmstest_force_connector(data->drm_fd,
					       data->output->config.connector,
					       FORCE_CONNECTOR_ON),
		      "Could not force DP connector on\n");
}

static void cleanup_connector(data_t *data)
{
	if (data->output->pending_crtc) {
		igt_plane_t *primary;

		primary = igt_output_get_plane_type(data->output,
						    DRM_PLANE_TYPE_PRIMARY);
		igt_plane_set_fb(primary, NULL);
		igt_output_set_crtc(data->output, NULL);
		igt_display_commit2(&data->display, COMMIT_ATOMIC);
	}

	igt_remove_fb(data->drm_fd, &data->fb);

	kmstest_force_connector(data->drm_fd,
				data->output->config.connector,
				FORCE_CONNECTOR_UNSPECIFIED);
	kmstest_force_edid(data->drm_fd,
			   data->output->config.connector, NULL);
}

static int try_modeset(data_t *data, const drmModeModeInfo *mode)
{
	igt_plane_t *primary;
	int ret;

	igt_display_reset(&data->display);

	igt_output_set_crtc(data->output, data->crtc);
	igt_output_override_mode(data->output, mode);

	primary = igt_output_get_plane_type(data->output,
					    DRM_PLANE_TYPE_PRIMARY);

	igt_create_pattern_fb(data->drm_fd,
			      mode->hdisplay, mode->vdisplay,
			      DRM_FORMAT_XRGB8888, DRM_FORMAT_MOD_LINEAR,
			      &data->fb);
	igt_plane_set_fb(primary, &data->fb);

	ret = igt_display_try_commit_atomic(&data->display,
					    DRM_MODE_ATOMIC_ALLOW_MODESET,
					    NULL);
	if (ret) {
		igt_plane_set_fb(primary, NULL);
		igt_output_set_crtc(data->output, NULL);
		igt_remove_fb(data->drm_fd, &data->fb);
	}

	return ret;
}

static bool audio_is_active(void)
{
	if (!eld_is_supported())
		return false;

	return eld_has_igt();
}

static void wait_for_eld(void)
{
	/* ELD creation is asynchronous; return as soon as it is available. */
	igt_wait(eld_has_igt(), 200, 10);
}

/* build_edid() always adds exactly one SAD; read it back. */
static bool get_eld_sad(struct eld_sad *sad)
{
	struct eld_entry eld;

	if (!eld_get_igt(&eld))
		return false;

	if (eld.sads_len == 0)
		return false;

	*sad = eld.sads[0];
	return true;
}

static void log_eld_sad(unsigned int declared, bool have_sad,
			const struct eld_sad *sad)
{
	char decl_str[128], eld_str[128], pruned_str[128];
	unsigned int eld_rates = have_sad ? sad->rates : 0;
	unsigned int pruned = declared & ~eld_rates;

	rates_to_str(declared, decl_str, sizeof(decl_str));
	rates_to_str(eld_rates, eld_str, sizeof(eld_str));
	rates_to_str(pruned, pruned_str, sizeof(pruned_str));

	igt_info("    SAD declared: %s\n", decl_str);
	if (have_sad)
		igt_info("    ELD reports:  %s (channels=%d)\n", eld_str, sad->channels);
	else
		igt_info("    ELD reports:  no SAD survived\n");
	if (pruned)
		igt_info("    Pruned:       %s\n", pruned_str);
}

/* Run the BPC x channels matrix for a given mode/hblank. */
static void test_audio_bw_matrix(data_t *data, const drmModeModeInfo *mode)
{
	int hblank = hblank_of(mode);

	igt_info("=== DP audio BW matrix: %s hblank=%d ===\n",
		 mode->name, hblank);

	for (int b = 0; b < ARRAY_SIZE(bpc_values); b++) {
		int bpc = bpc_values[b];

		for (int c = 0; c < ARRAY_SIZE(channel_values); c++) {
			int channels = channel_values[c];
			const struct edid *edid;
			unsigned int expected_rates;
			int expected_channels, avail, actual_bpc, ret;
			bool audio, have_sad;
			struct eld_sad sad;

			edid = build_edid(channels);
			force_edid_and_connector(data, edid);

			igt_output_set_prop_value(data->output,
						  IGT_CONNECTOR_MAX_BPC, bpc);

			igt_info("\n  %dbpc %dch hblank=%d\n", bpc, channels, hblank);

			ret = try_modeset(data, mode);

			if (ret) {
				igt_info("    modeset: REJECTED\n");
				cleanup_connector(data);
				continue;
			}

			wait_for_eld();

			actual_bpc = igt_get_crtc_current_bpc(data->crtc);
			avail = dp_hblank_bytes_available(mode, actual_bpc);
			expected_rates = expected_eld_rates(mode, avail, channels,
							    &expected_channels);

			audio = audio_is_active();
			have_sad = audio && get_eld_sad(&sad);

			igt_info("    modeset: OK (actual bpc=%d, avail=%d bytes)\n",
				 actual_bpc, avail);
			igt_info("    audio:   %s\n", audio ? "active" : "inactive");

			igt_assert_f(!(expected_rates && !audio),
				     "Audio inactive with %d bytes available\n", avail);

			if (expected_rates) {
				igt_assert_f(have_sad, "Expected a surviving SAD, found none\n");
				igt_assert_eq(sad.channels, expected_channels);
				igt_assert_eq(sad.rates, expected_rates);
			} else if (have_sad) {
				/*
				 * TODO: has_audio is not cleared when no SAD
				 * survives (matches the HDMI path today), so
				 * audio can stay active with zero SADs. A SAD
				 * surviving here regardless is a real bug.
				 */
				igt_assert_f(false,
					     "SAD survived with 0 bytes available\n");
			}

			log_eld_sad(ALL_SAMPLE_RATES, have_sad, &sad);

			cleanup_connector(data);
		}
	}

	igt_info("\n=== End matrix ===\n");
}

static void test_audio_bw_wide(data_t *data)
{
	test_audio_bw_matrix(data, &mode_1080p_hblank160);
}

static void test_audio_bw_narrow(data_t *data)
{
	test_audio_bw_matrix(data, &mode_1080p_hblank48);
}

static void test_audio_recovery(data_t *data, enum igt_suspend_state state,
				bool runtime)
{
	const struct edid *edid;
	bool audio_before, audio_after, have_before, have_after;
	struct eld_sad sad_before = {}, sad_after = {};
	int ret;

	edid = build_edid(8);
	force_edid_and_connector(data, edid);

	igt_output_set_prop_value(data->output, IGT_CONNECTOR_MAX_BPC, 6);

	ret = try_modeset(data, &mode_1080p_hblank48);
	igt_require(ret == 0);

	wait_for_eld();

	audio_before = audio_is_active();
	have_before = audio_before && get_eld_sad(&sad_before);
	igt_info("Before %s: audio=%d channels=%d rates=0x%x\n",
		 runtime ? "DPMS cycle" : "suspend",
		 audio_before, sad_before.channels, sad_before.rates);

	if (runtime) {
		kmstest_set_connector_dpms(data->drm_fd,
					   data->output->config.connector,
					   DRM_MODE_DPMS_OFF);
		kmstest_set_connector_dpms(data->drm_fd,
					   data->output->config.connector,
					   DRM_MODE_DPMS_ON);
	} else {
		igt_system_suspend_autoresume(state, SUSPEND_TEST_NONE);
	}

	wait_for_eld();

	audio_after = audio_is_active();
	have_after = audio_after && get_eld_sad(&sad_after);
	igt_info("After %s:  audio=%d channels=%d rates=0x%x\n",
		 runtime ? "DPMS cycle" : "suspend",
		 audio_after, sad_after.channels, sad_after.rates);

	igt_assert_eq(audio_before, audio_after);
	igt_assert_eq(have_before, have_after);
	if (have_before) {
		igt_assert_eq(sad_before.channels, sad_after.channels);
		igt_assert_eq(sad_before.rates, sad_after.rates);
	}

	cleanup_connector(data);
}

int igt_main()
{
	data_t data = {};

	igt_fixture() {
		int link_rate;

		data.drm_fd = drm_open_driver_master(DRIVER_INTEL | DRIVER_XE);
		igt_require(is_intel_device(data.drm_fd));

		data.devid = intel_get_drm_devid(data.drm_fd);
		igt_require_f(intel_display_ver(data.devid) >= MIN_DISPLAY_VER,
			      "DP audio bandwidth checks are only implemented from "
			      "display version %d\n", MIN_DISPLAY_VER);

		kmstest_set_vt_graphics_mode();
		igt_display_require(&data.display, data.drm_fd);

		data.output = find_dp_output(&data.display);
		igt_require_f(data.output, "No non-MST DisplayPort connector found\n");

		data.crtc = igt_first_crtc(&data.display);
		igt_require_f(data.crtc, "No usable CRTC found\n");

		/*
		 * The implemented variant covers 8b/10b only: UHBR (128b/132b)
		 * maps to the symbol timing generator variant, unimplemented.
		 * Establish the link once to check which coding is in use.
		 */
		force_edid_and_connector(&data, build_edid(2));
		igt_output_set_prop_value(data.output, IGT_CONNECTOR_MAX_BPC, 8);
		igt_require(try_modeset(&data, &mode_1080p_hblank160) == 0);
		wait_for_eld();

		link_rate = igt_dp_get_current_link_rate(data.drm_fd, data.output);
		cleanup_connector(&data);

		igt_require_f(link_rate < UHBR_LINK_RATE_KBPS,
			      "Link is running at a UHBR rate (%d kb/s); the "
			      "implemented variant does not apply\n", link_rate);
	}

	igt_describe("Validate DP audio bandwidth with 160-pixel horizontal "
		     "blanking across BPC and channel combinations.");
	igt_subtest("audio-bw-hblank160")
		test_audio_bw_wide(&data);

	igt_describe("Validate DP audio bandwidth with 48-pixel horizontal "
		     "blanking across BPC and channel combinations, including "
		     "the channel count step-down.");
	igt_subtest("audio-bw-hblank48")
		test_audio_bw_narrow(&data);

	igt_describe("Validate audio recovery after suspend to memory with "
		     "constrained hblank.");
	igt_subtest("suspend-mem-audio-recovery")
		test_audio_recovery(&data, SUSPEND_STATE_MEM, false);

	igt_describe("Validate audio recovery after suspend to disk "
		     "(hibernate) with constrained hblank.");
	igt_subtest("suspend-disk-audio-recovery")
		test_audio_recovery(&data, SUSPEND_STATE_DISK, false);

	igt_describe("Validate audio recovery after a DPMS off/on cycle "
		     "with constrained hblank.");
	igt_subtest("dpms-audio-recovery")
		test_audio_recovery(&data, 0, true);

	igt_fixture() {
		igt_display_fini(&data.display);
		drm_close_driver(data.drm_fd);
	}
}
