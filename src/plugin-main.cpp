// OBS module entry point: registers the Multistream dock and forwards OBS events to it.
#include "dock.hpp"

#include <obs-frontend-api.h>
#include <obs-module.h>

#include <QMainWindow>
#include <QPointer>

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE("obs-multistream-dock", "en-US")
OBS_MODULE_AUTHOR("obs-multistream-dock contributors")

#ifndef PLUGIN_VERSION
#define PLUGIN_VERSION "0.0.0"
#endif

static constexpr const char *kDockId = "obs-multistream-dock";
static QPointer<msd::MultistreamDock> g_dock;

MODULE_EXPORT const char *obs_module_name(void)
{
	return "Multistream Dock";
}

MODULE_EXPORT const char *obs_module_description(void)
{
	return obs_module_text("Description");
}

static void OnFrontendEvent(enum obs_frontend_event event, void *)
{
	if (!g_dock)
		return;
	switch (event) {
	case OBS_FRONTEND_EVENT_FINISHED_LOADING:
		g_dock->OnObsReady();
		break;
	case OBS_FRONTEND_EVENT_STREAMING_STARTED:
		g_dock->OnObsStreamStarted();
		break;
	case OBS_FRONTEND_EVENT_STREAMING_STOPPING:
		g_dock->OnObsStreamStopping();
		break;
	case OBS_FRONTEND_EVENT_EXIT:
		// Release every output/encoder while libobs is still fully alive.
		g_dock->Shutdown();
		break;
	default:
		break;
	}
}

static void OnSave(obs_data_t *, bool saving, void *)
{
	if (saving && g_dock)
		g_dock->Save();
}

bool obs_module_load(void)
{
	blog(LOG_INFO, "[multistream-dock] loaded version %s", PLUGIN_VERSION);
	return true;
}

void obs_module_post_load(void)
{
	auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	auto *dock = new msd::MultistreamDock(main);
	if (!obs_frontend_add_dock_by_id(kDockId, "Multistream", dock)) {
		blog(LOG_ERROR, "[multistream-dock] could not add dock");
		delete dock;
		return;
	}
	g_dock = dock;
	obs_frontend_add_event_callback(OnFrontendEvent, nullptr);
	obs_frontend_add_save_callback(OnSave, nullptr);
}

void obs_module_unload(void)
{
	obs_frontend_remove_event_callback(OnFrontendEvent, nullptr);
	obs_frontend_remove_save_callback(OnSave, nullptr);
}
