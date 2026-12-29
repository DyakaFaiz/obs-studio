#include <obs-module.h>
#include <graphics/image-file.h>

/* clang-format off */

#define S_STRENGTH              "strength"
#define S_SOFTNESS              "softness"
#define S_DIRECTION             "direction"
#define S_LOGO                  "logo"
#define S_SHADOW                "shadow"
#define S_SOUND_ON              "sound_enabled"
#define S_SOUND_IN              "sound"
#define S_SOUND_OUT             "sound_out"
#define S_SOUND_VOLUME          "sound_volume"
#define S_SOUND_MONITOR         "sound_monitor"

#define SOUND_IN                0
#define SOUND_OUT               1
#define SOUND_COUNT             2

#define S_HOLD                  "hold"
#define S_MOVE                  "move"

/* fixed parts of the logo transition, in milliseconds */
#define LOGO_GROW_MS            300
#define LOGO_CHANGE_MS          200
/* one full bob of the floating logo */
#define LOGO_BOB_MS             2400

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
	gs_eparam_t *times_param;
	/* progress values handed to the shader, see logo_times there */
	struct vec4 logo_times;
	gs_eparam_t *float_param;
	float float_cycles;

	gs_image_file_ex_t logo;

	/* sound effects of the logo transition, private media sources for arriving and leaving */
	obs_source_t *sound[SOUND_COUNT];
	bool sound_playing[SOUND_COUNT];
	bool exit_sound_played;
	/* the next scene's videos are started over when that scene comes into view */
	bool media_restarted;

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

static void stylized_stop_sound(struct stylized_info *s)
{
	for (size_t i = 0; i < SOUND_COUNT; i++) {
		if (s->sound[i] && s->sound_playing[i])
			obs_source_remove_active_child(s->source, s->sound[i]);
		s->sound_playing[i] = false;
	}
}

static void stylized_release_sounds(struct stylized_info *s)
{
	stylized_stop_sound(s);
	for (size_t i = 0; i < SOUND_COUNT; i++) {
		obs_source_release(s->sound[i]);
		s->sound[i] = NULL;
	}
}

/* Starts a sound effect from its beginning. */
static void stylized_play_sound(struct stylized_info *s, size_t index)
{
	if (!s->sound[index])
		return;

	if (s->sound_playing[index]) {
		obs_source_media_restart(s->sound[index]);
	} else {
		/* activating it starts it from the beginning */
		obs_source_add_active_child(s->source, s->sound[index]);
		s->sound_playing[index] = true;
	}
}

static void stylized_update_sound(struct stylized_info *s, obs_data_t *settings)
{
	if (!obs_data_get_bool(settings, S_SOUND_ON)) {
		stylized_release_sounds(s);
		return;
	}

	/* monitoring is how the sound reaches this computer's speakers */
	const bool monitor = obs_data_get_bool(settings, S_SOUND_MONITOR);
	const float volume = (float)obs_data_get_int(settings, S_SOUND_VOLUME) / 100.0f;
	const char *settings_keys[SOUND_COUNT] = {S_SOUND_IN, S_SOUND_OUT};
	const char *builtins[SOUND_COUNT] = {"logo_swoosh_in.wav", "logo_swoosh_out.wav"};

	for (size_t i = 0; i < SOUND_COUNT; i++) {
		const char *file = obs_data_get_string(settings, settings_keys[i]);
		char *builtin = *file ? NULL : obs_module_file(builtins[i]);

		obs_data_t *media = obs_data_create();
		obs_data_set_string(media, "local_file", *file ? file : builtin);
		obs_data_set_bool(media, "is_local_file", true);
		obs_data_set_bool(media, "looping", false);
		obs_data_set_bool(media, "restart_on_activate", true);
		obs_data_set_bool(media, "close_when_inactive", false);

		if (s->sound[i])
			obs_source_update(s->sound[i], media);
		else
			s->sound[i] = obs_source_create_private("ffmpeg_source", "logo-fly-sound", media);

		obs_data_release(media);
		bfree(builtin);

		if (!s->sound[i])
			continue;

		obs_source_set_volume(s->sound[i], volume);
		obs_source_set_monitoring_enabled(s->sound[i], monitor);
	}
}

static void stylized_transition_start(void *data)
{
	struct stylized_info *s = data;

	s->exit_sound_played = false;
	s->media_restarted = false;
	stylized_play_sound(s, SOUND_IN);
}

static void stylized_transition_stop(void *data)
{
	stylized_stop_sound(data);
}

/* The logo transition sets its own length, so the hold lasts exactly as long as asked whatever the
 * duration field says: fly in, float in the middle, change scenes, fly out. */
static void stylized_update_timing(struct stylized_info *s, obs_data_t *settings)
{
	const int move = (int)obs_data_get_int(settings, S_MOVE);
	const int hold = (int)(obs_data_get_double(settings, S_HOLD) * 1000.0);
	const int arrive = move;
	const int change = arrive + hold;
	const int leave = change + LOGO_CHANGE_MS;
	const int total = leave + move;
	/* the growth must be over before the logo leaves, also with a very short hold */
	const int grown = arrive + (hold + LOGO_CHANGE_MS < LOGO_GROW_MS ? hold + LOGO_CHANGE_MS : LOGO_GROW_MS);

	vec4_set(&s->logo_times, (float)arrive / (float)total, (float)grown / (float)total,
		 (float)change / (float)total, (float)leave / (float)total);
	s->float_cycles = (float)(leave - arrive) / (float)LOGO_BOB_MS;
	obs_transition_enable_fixed(s->source, true, (uint32_t)total);
}

struct source_search {
	obs_source_t *wanted;
	bool found;
};

static void find_source(obs_source_t *parent, obs_source_t *source, void *param)
{
	UNUSED_PARAMETER(parent);

	struct source_search *search = param;
	if (source == search->wanted)
		search->found = true;
}

/* Starts a video over if it is one that begins from the start whenever its scene is shown, and it
 * is not already playing in the outgoing scene. */
static void restart_incoming_media(obs_source_t *parent, obs_source_t *source, void *param)
{
	UNUSED_PARAMETER(parent);

	if (!(obs_source_get_output_flags(source) & OBS_SOURCE_CONTROLLABLE_MEDIA))
		return;

	obs_data_t *settings = obs_source_get_settings(source);
	const char *id = obs_source_get_unversioned_id(source);
	bool restarts = false;
	if (strcmp(id, "ffmpeg_source") == 0)
		restarts = obs_data_get_bool(settings, "restart_on_activate");
	else if (strcmp(id, "vlc_source") == 0)
		restarts = strcmp(obs_data_get_string(settings, "playback_behavior"), "stop_restart") == 0;
	obs_data_release(settings);

	if (!restarts)
		return;

	obs_source_t *outgoing = param;
	struct source_search search = {source, false};
	if (outgoing)
		obs_source_enum_active_tree(outgoing, find_source, &search);
	if (!search.found)
		obs_source_media_restart(source);
}

static void stylized_restart_next_scene(struct stylized_info *s)
{
	obs_source_t *a = obs_transition_get_source(s->source, OBS_TRANSITION_SOURCE_A);
	obs_source_t *b = obs_transition_get_source(s->source, OBS_TRANSITION_SOURCE_B);

	if (b)
		obs_source_enum_active_tree(b, restart_incoming_media, a);

	obs_source_release(a);
	obs_source_release(b);
}

static void stylized_video_tick(void *data, float seconds)
{
	UNUSED_PARAMETER(seconds);

	struct stylized_info *s = data;
	if (!s->type->logo || !obs_transition_is_active(s->source))
		return;

	const float t = obs_transition_get_time(s->source);
	if (!s->media_restarted && t >= s->logo_times.z && t < 1.0f) {
		s->media_restarted = true;
		stylized_restart_next_scene(s);
	}

	if (!s->sound_playing[SOUND_IN])
		return;
	if (!s->exit_sound_played && t >= s->logo_times.w) {
		s->exit_sound_played = true;
		stylized_play_sound(s, SOUND_OUT);
	}
}

static void stylized_enum_active_sources(void *data, obs_source_enum_proc_t enum_callback, void *param)
{
	struct stylized_info *s = data;
	for (size_t i = 0; i < SOUND_COUNT; i++) {
		if (s->sound[i] && s->sound_playing[i])
			enum_callback(s->source, s->sound[i], param);
	}
}

static void stylized_enum_all_sources(void *data, obs_source_enum_proc_t enum_callback, void *param)
{
	struct stylized_info *s = data;
	for (size_t i = 0; i < SOUND_COUNT; i++) {
		if (s->sound[i])
			enum_callback(s->source, s->sound[i], param);
	}
}

static void stylized_update(void *data, obs_data_t *settings)
{
	struct stylized_info *s = data;

	if (s->type->logo)
		stylized_load_logo(s, obs_data_get_string(settings, S_LOGO));
	if (s->type->logo) {
		stylized_update_timing(s, settings);
		stylized_update_sound(s, settings);
	}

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
	s->times_param = gs_effect_get_param_by_name(effect, "logo_times");
	s->float_param = gs_effect_get_param_by_name(effect, "float_cycles");

	stylized_update(s, settings);
	return s;
}

static void stylized_destroy(void *data)
{
	struct stylized_info *s = data;

	stylized_release_sounds(s);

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
		obs_properties_add_float_slider(props, S_HOLD, obs_module_text("LogoFly.Hold"), 0.0, 5.0, 0.1);
		obs_properties_add_int_slider(props, S_MOVE, obs_module_text("LogoFly.Move"), 300, 2000, 50);

		obs_properties_add_bool(props, S_SOUND_ON, obs_module_text("LogoFly.SoundOn"));
		obs_properties_add_path(props, S_SOUND_IN, obs_module_text("LogoFly.SoundIn"), OBS_PATH_FILE,
					"Audio (*.wav *.mp3 *.ogg *.m4a *.flac *.aac);;All Files (*.*)", NULL);
		obs_properties_add_path(props, S_SOUND_OUT, obs_module_text("LogoFly.SoundOut"), OBS_PATH_FILE,
					"Audio (*.wav *.mp3 *.ogg *.m4a *.flac *.aac);;All Files (*.*)", NULL);
		obs_properties_add_int_slider(props, S_SOUND_VOLUME, obs_module_text("LogoFly.SoundVolume"), 0, 100,
					      1);
		obs_properties_add_bool(props, S_SOUND_MONITOR, obs_module_text("LogoFly.SoundMonitor"));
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
			obs_data_set_default_double(settings, S_HOLD, 1.0);
			obs_data_set_default_int(settings, S_MOVE, 600);
			obs_data_set_default_bool(settings, S_SOUND_ON, true);
			obs_data_set_default_int(settings, S_SOUND_VOLUME, 80);
			obs_data_set_default_bool(settings, S_SOUND_MONITOR, true);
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
	gs_effect_set_vec4(s->times_param, &s->logo_times);
	gs_effect_set_float(s->float_param, s->float_cycles);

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

/* The logo transition's sound follows its picture: the old scene is heard alone until the new one
 * comes into view, then they cross over until the end. The curve is S-shaped so the new sound starts
 * quietly, and the two gains add up to 1, so sound that is in both scenes does not dip. */
static float mix_b_logo(void *data, float t)
{
	const struct stylized_info *s = data;
	const float start = s->logo_times.z;
	float p = start < 1.0f ? (t - start) / (1.0f - start) : t;

	if (p < 0.0f)
		p = 0.0f;
	else if (p > 1.0f)
		p = 1.0f;
	return p * p * (3.0f - 2.0f * p);
}

static float mix_a_logo(void *data, float t)
{
	return 1.0f - mix_b_logo(data, t);
}

static void add_audio(struct obs_source_audio_mix *audio, obs_source_t *source, uint32_t mixers, size_t channels)
{
	struct obs_source_audio_mix sound;
	obs_source_get_audio_mix(source, &sound);

	for (size_t mix = 0; mix < MAX_AUDIO_MIXES; mix++) {
		if ((mixers & (1 << mix)) == 0)
			continue;

		for (size_t ch = 0; ch < channels; ch++) {
			float *out = audio->output[mix].data[ch];
			const float *in = sound.output[mix].data[ch];
			for (size_t i = 0; i < AUDIO_OUTPUT_FRAMES; i++)
				out[i] += in[i];
		}
	}
}

static bool stylized_audio_render(void *data, uint64_t *ts_out, struct obs_source_audio_mix *audio, uint32_t mixers,
				  size_t channels, size_t sample_rate)
{
	struct stylized_info *s = data;
	const bool success = obs_transition_audio_render(s->source, ts_out, audio, mixers, channels, sample_rate,
							 s->type->logo ? mix_a_logo : mix_a,
							 s->type->logo ? mix_b_logo : mix_b);

	bool mixed = false;
	for (size_t i = 0; i < SOUND_COUNT; i++) {
		if (!s->sound_playing[i] || obs_source_audio_pending(s->sound[i]))
			continue;

		const uint64_t ts = obs_source_get_audio_timestamp(s->sound[i]);
		if (!ts)
			continue;
		if (!*ts_out || ts < *ts_out)
			*ts_out = ts;

		add_audio(audio, s->sound[i], mixers, channels);
		mixed = true;
	}

	return success || mixed;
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
			.transition_start = stylized_transition_start,
			.transition_stop = stylized_transition_stop,
			.video_tick = stylized_video_tick,
			.enum_active_sources = stylized_enum_active_sources,
			.enum_all_sources = stylized_enum_all_sources,
			.get_properties2 = stylized_properties,
			.get_defaults2 = stylized_defaults,
		};

		obs_register_source(&info);
	}
}
