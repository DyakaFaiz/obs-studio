#include <obs-module.h>
#include <graphics/image-file.h>

/* clang-format off */

#define S_STRENGTH              "strength"
#define S_SOFTNESS              "softness"
#define S_DIRECTION             "direction"
#define S_LOGO                  "logo"
#define S_SHADOW                "shadow"

#define T_SOFTNESS              obs_module_text("Wipe.Softness")
#define T_DIRECTION             obs_module_text("Direction")

#define DIR_LEFT                0
#define DIR_RIGHT               1
#define DIR_UP                  2
#define DIR_DOWN                3

/* clang-format on */

struct stylized_type {
	const char *id;
	const char *tech_name;
	const char *name_key;
	/* NULL for types that have no strength setting (directional wipe) */
	const char *strength_key;
	double default_strength;
	bool directional;
	/* flies a user picture across the screen; strength is its size */
	bool logo;
};

static const struct stylized_type stylized_types[] = {
	{"glitch_transition", "Glitch", "GlitchTransition", "Glitch.Intensity", 0.7, false},
	{"blur_transition", "Blur", "BlurTransition", "Blur.Strength", 0.5, false},
	{"directional_wipe_transition", "Wipe", "WipeTransition", NULL, 0.0, true},
	{"zoom_transition", "Zoom", "ZoomTransition", "Zoom.Amount", 0.6, false},
	{"spin_transition", "Spin", "SpinTransition", "Spin.Rotation", 0.5, false},
	{"pixelate_transition", "Pixelate", "PixelateTransition", "Pixelate.BlockSize", 0.6, false},
	{"ripple_transition", "Ripple", "RippleTransition", "Ripple.Amount", 0.6, false},
	{"page_curl_transition", "PageCurl", "PageCurlTransition", "PageCurl.Radius", 0.5, false},
	{"dissolve_transition", "Dissolve", "DissolveTransition", "Dissolve.GrainSize", 0.3, false},
	{"logo_fly_transition", "LogoFly", "LogoFlyTransition", "LogoFly.Size", 0.35, false, true},
};

struct stylized_info {
	obs_source_t *source;
	const struct stylized_type *type;

	gs_effect_t *effect;
	gs_eparam_t *a_param;
	gs_eparam_t *b_param;
	gs_eparam_t *progress_param;
	gs_eparam_t *texel_param;
	gs_eparam_t *strength_param;
	gs_eparam_t *dir_param;
	gs_eparam_t *softness_param;
	gs_eparam_t *logo_param;
	gs_eparam_t *logo_aspect_param;
	gs_eparam_t *shadow_param;

	gs_image_file_ex_t logo;

	float strength;
	float softness;
	float shadow;
	struct vec2 wipe_dir;
};

static const char *stylized_get_name(void *type_data)
{
	const struct stylized_type *type = type_data;
	return obs_module_text(type->name_key);
}

static void stylized_load_logo(struct stylized_info *s, const char *path)
{
	obs_enter_graphics();
	gs_image_file_ex_free(&s->logo);
	if (path && *path) {
		gs_image_file_ex_init(&s->logo, path, GS_IMAGE_ALPHA_STRAIGHT);
		gs_image_file_ex_init_texture(&s->logo);
		if (!s->logo.loaded)
			blog(LOG_WARNING, "Could not load transition logo '%s'", path);
	}
	obs_leave_graphics();
}

static void stylized_update(void *data, obs_data_t *settings)
{
	struct stylized_info *s = data;

	if (s->type->logo)
		stylized_load_logo(s, obs_data_get_string(settings, S_LOGO));

	s->strength = (float)obs_data_get_double(settings, S_STRENGTH);
	s->softness = (float)obs_data_get_double(settings, S_SOFTNESS);
	s->shadow = (float)obs_data_get_double(settings, S_SHADOW);

	/* direction names the side the new scene enters from, like Swipe/Slide */
	switch ((int)obs_data_get_int(settings, S_DIRECTION)) {
	case DIR_RIGHT:
		vec2_set(&s->wipe_dir, -1.0f, 0.0f);
		break;
	case DIR_UP:
		vec2_set(&s->wipe_dir, 0.0f, 1.0f);
		break;
	case DIR_DOWN:
		vec2_set(&s->wipe_dir, 0.0f, -1.0f);
		break;
	case DIR_LEFT:
	default:
		vec2_set(&s->wipe_dir, 1.0f, 0.0f);
		break;
	}
}

static void *stylized_create(obs_data_t *settings, obs_source_t *source)
{
	struct stylized_info *s;
	char *file = obs_module_file("stylized_transition.effect");
	gs_effect_t *effect;

	obs_enter_graphics();
	effect = gs_effect_create_from_file(file, NULL);
	obs_leave_graphics();
	bfree(file);

	if (!effect) {
		blog(LOG_ERROR, "Could not open stylized_transition.effect");
		return NULL;
	}

	s = bzalloc(sizeof(*s));
	s->source = source;
	s->effect = effect;
	s->type = obs_source_get_type_data(source);
	s->a_param = gs_effect_get_param_by_name(effect, "tex_a");
	s->b_param = gs_effect_get_param_by_name(effect, "tex_b");
	s->progress_param = gs_effect_get_param_by_name(effect, "progress");
	s->texel_param = gs_effect_get_param_by_name(effect, "texel");
	s->strength_param = gs_effect_get_param_by_name(effect, "strength");
	s->dir_param = gs_effect_get_param_by_name(effect, "wipe_dir");
	s->softness_param = gs_effect_get_param_by_name(effect, "softness");
	s->logo_param = gs_effect_get_param_by_name(effect, "logo_tex");
	s->logo_aspect_param = gs_effect_get_param_by_name(effect, "logo_aspect");
	s->shadow_param = gs_effect_get_param_by_name(effect, "shadow");

	stylized_update(s, settings);
	return s;
}

static void stylized_destroy(void *data)
{
	struct stylized_info *s = data;

	obs_enter_graphics();
	gs_image_file_ex_free(&s->logo);
	gs_effect_destroy(s->effect);
	obs_leave_graphics();

	bfree(s);
}

static obs_properties_t *stylized_properties(void *data, void *type_data)
{
	UNUSED_PARAMETER(data);

	const struct stylized_type *type = type_data;
	obs_properties_t *props = obs_properties_create();

	if (type->directional) {
		obs_property_t *p = obs_properties_add_list(props, S_DIRECTION, T_DIRECTION, OBS_COMBO_TYPE_LIST,
							    OBS_COMBO_FORMAT_INT);
		obs_property_list_add_int(p, obs_module_text("Direction.Left"), DIR_LEFT);
		obs_property_list_add_int(p, obs_module_text("Direction.Right"), DIR_RIGHT);
		obs_property_list_add_int(p, obs_module_text("Direction.Up"), DIR_UP);
		obs_property_list_add_int(p, obs_module_text("Direction.Down"), DIR_DOWN);

		obs_properties_add_float_slider(props, S_SOFTNESS, T_SOFTNESS, 0.0, 1.0, 0.01);
	} else {
		obs_properties_add_float_slider(props, S_STRENGTH, obs_module_text(type->strength_key), 0.0, 1.0,
						0.05);
	}

	if (type->logo) {
		obs_properties_add_path(props, S_LOGO, obs_module_text("LogoFly.Image"), OBS_PATH_FILE,
					"Images (*.png *.jpg *.jpeg *.bmp *.gif *.webp);;All Files (*.*)", NULL);
		obs_properties_add_float_slider(props, S_SOFTNESS, obs_module_text("LogoFly.Blur"), 0.0, 1.0, 0.05);
		obs_properties_add_float_slider(props, S_SHADOW, obs_module_text("LogoFly.Shadow"), 0.0, 1.0, 0.05);
	}

	return props;
}

static void stylized_defaults(void *type_data, obs_data_t *settings)
{
	const struct stylized_type *type = type_data;

	if (type->directional) {
		obs_data_set_default_int(settings, S_DIRECTION, DIR_LEFT);
		obs_data_set_default_double(settings, S_SOFTNESS, 0.1);
	} else {
		obs_data_set_default_double(settings, S_STRENGTH, type->default_strength);
		if (type->logo) {
			obs_data_set_default_double(settings, S_SOFTNESS, 0.6);
			obs_data_set_default_double(settings, S_SHADOW, 0.6);
		}
	}
}

static void stylized_callback(void *data, gs_texture_t *a, gs_texture_t *b, float t, uint32_t cx, uint32_t cy)
{
	struct stylized_info *s = data;

	const bool previous = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(true);

	gs_effect_set_texture_srgb(s->a_param, a);
	gs_effect_set_texture_srgb(s->b_param, b);
	gs_effect_set_float(s->progress_param, t);

	struct vec2 texel;
	vec2_set(&texel, 1.0f / (float)cx, 1.0f / (float)cy);
	gs_effect_set_vec2(s->texel_param, &texel);

	gs_effect_set_float(s->strength_param, s->strength);
	gs_effect_set_vec2(s->dir_param, &s->wipe_dir);
	gs_effect_set_float(s->softness_param, s->softness);

	/* an aspect of 0 tells the shader that there is no logo */
	gs_texture_t *logo = s->type->logo ? s->logo.texture : NULL;
	float logo_aspect = 0.0f;
	if (logo && s->logo.cy)
		logo_aspect = (float)s->logo.cx / (float)s->logo.cy;
	if (logo)
		gs_effect_set_texture_srgb(s->logo_param, logo);
	gs_effect_set_float(s->logo_aspect_param, logo_aspect);
	gs_effect_set_float(s->shadow_param, s->shadow);

	while (gs_effect_loop(s->effect, s->type->tech_name))
		gs_draw_sprite(NULL, 0, cx, cy);

	gs_enable_framebuffer_srgb(previous);
}

static void stylized_video_render(void *data, gs_effect_t *effect)
{
	UNUSED_PARAMETER(effect);

	struct stylized_info *s = data;
	obs_transition_video_render(s->source, stylized_callback);
}

static float mix_a(void *data, float t)
{
	UNUSED_PARAMETER(data);
	return 1.0f - t;
}

static float mix_b(void *data, float t)
{
	UNUSED_PARAMETER(data);
	return t;
}

/* An S-shaped crossfade: the new sound starts very quietly and the old one tails off softly. The two
 * gains add up to 1, so sound that is in both scenes does not dip. */
static float mix_a_soft(void *data, float t)
{
	UNUSED_PARAMETER(data);
	return 1.0f - t * t * (3.0f - 2.0f * t);
}

static float mix_b_soft(void *data, float t)
{
	UNUSED_PARAMETER(data);
	return t * t * (3.0f - 2.0f * t);
}

static bool stylized_audio_render(void *data, uint64_t *ts_out, struct obs_source_audio_mix *audio, uint32_t mixers,
				  size_t channels, size_t sample_rate)
{
	struct stylized_info *s = data;
	return obs_transition_audio_render(s->source, ts_out, audio, mixers, channels, sample_rate,
					   s->type->logo ? mix_a_soft : mix_a, s->type->logo ? mix_b_soft : mix_b);
}

void register_stylized_transitions(void)
{
	for (size_t i = 0; i < sizeof(stylized_types) / sizeof(stylized_types[0]); i++) {
		struct obs_source_info info = {
			.id = stylized_types[i].id,
			.type = OBS_SOURCE_TYPE_TRANSITION,
			.type_data = (void *)&stylized_types[i],
			.get_name = stylized_get_name,
			.create = stylized_create,
			.destroy = stylized_destroy,
			.update = stylized_update,
			.video_render = stylized_video_render,
			.audio_render = stylized_audio_render,
			.get_properties2 = stylized_properties,
			.get_defaults2 = stylized_defaults,
		};

		obs_register_source(&info);
	}
}
