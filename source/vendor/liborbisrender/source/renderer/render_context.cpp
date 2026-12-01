#include "render_context.h"
#include <video_out.h>
#include <pthread.h>

// DeadOps diagnostic hook: set by overlay.cpp to receive create() stage logs.
// Declared weak with a default no-op so the library stays standalone-buildable.
extern "C" {
    __attribute__((weak)) void deadops_rc_log(const char* msg);
    __attribute__((weak)) void deadops_rc_log(const char* msg) { (void)msg; }
    __attribute__((weak)) void deadops_rc_error(const char* msg);
    __attribute__((weak)) void deadops_rc_error(const char* msg) { (void)msg; }
}
// Forward every stage to the host so T9 renderer bring-up can be diagnosed.
inline void rc_log_filtered(const char* m) {
    if (m) deadops_rc_log(m);
}
inline void rc_error_filtered(const char* m) {
    if (m) deadops_rc_error(m);
}
#define RC_LOG(m) rc_log_filtered(m)
// Every LOG_ERROR in this translation unit also reaches the host's log.txt.
#undef LOG_ERROR
#define LOG_ERROR(fmt, ...) do { \
    char rc_err_buf[512]; \
    snprintf(rc_err_buf, sizeof(rc_err_buf), fmt, ##__VA_ARGS__); \
    rc_error_filtered(rc_err_buf); \
    printf("[ERROR] %s", rc_err_buf); \
} while (0)

const constexpr liborbisutil::memory::pattern<13> sceVideoOutGet_sig{
	"E8 {????????} 48 85 C0 74 ?? 49 89 C6"
};

const constexpr liborbisutil::memory::pattern<9> video_out_handle_sig{
	"8B 3D {????????} 45 31 FF"
};

// ImGui's CPU-side allocations must never depend on the direct-memory pool.
// Cold War can leave the onion allocator as small as 2 MB; once the command
// buffers are carved out, the font atlas build asks for more than is left,
// gets nullptr, and crashes inside Build(). The atlas is CPU data uploaded to
// a GNM texture later, so ordinary heap is the correct backing store here.
void* allocMem(size_t size, void* userData)
{
	(void)userData;
	return malloc(size);
}
void freeMem(void* ptr, void* userData)
{
	(void)userData;
	free(ptr);
}

eqevent::~eqevent()
{
}

void eqevent::create(const std::string& name)
{
	SceKernelEqueue event_queue;
	auto res = sceKernelCreateEqueue(&event_queue, name.data());
	if (res < 0)
	{
		LOG_ERROR("failed to create event queue: 0x%08X\n", res);
		return;
	}

	this->equeue = event_queue;
	this->name = name;
}

void eqevent::release()
{
	if (!equeue) return;
	sceKernelDeleteEqueue(equeue);
	equeue = nullptr;
}

bool eqevent::wait()
{
	SceKernelEvent ev;
	int num;
	sceKernelWaitEqueue(equeue, &ev, 1, &num, nullptr);
	return true;
}

bool render_context::create(uint32_t flags, std::function<void(int)> user_callback, std::function<void(ImGuiIO&)> load_fonts_cb)
{
	RC_LOG("create: ENTER");
	if (is_initialized())
	{
		RC_LOG("create: already initialized");
		return false;
	}

	render_context::flags = flags;
	render_context::user_callback = user_callback;

	bool imguiCreated = false;
	auto fail = [&]() -> bool {
		if (flags & StateRunning) { release(); return false; }
		if (imguiCreated) {
			ImGui_ImplGnm_Shutdown();
			ImGui_ImplOrbis_Shutdown();
			ImGui::DestroyContext();
		}
		release_hooks();
		clear_submits();
		release_device();
		release_render_targets();
		release_event_queue();
		release_contexts();
		release_garlic_allocator();
		release_onion_allocator();
		render_context::flags = 0;
		return false;
	};

	RC_LOG("create: making garlic allocator");
	if (!create_garlic_allocator((25u*1024u*1024u)))
	{
		RC_LOG("FAIL: create_garlic_allocator");
		return fail();
	}

	RC_LOG("create: making onion allocator");
	if (!create_onion_allocator((25u*1024u*1024u)))
	{
		RC_LOG("FAIL: create_onion_allocator");
		return fail();
	}
	RC_LOG("create: allocators OK");

	texture::allocator = garlic_memory_allocator;
	RC_LOG("create: texture allocator set");

	debug_ctx.frame_fps_history.resize(120, 0.0f);
	debug_ctx.last_frame_time = sceKernelGetProcessTime();
	RC_LOG("create: debug ctx ready");

	release_label = reinterpret_cast<volatile uint64_t*>(garlic_memory_allocator->allocate(sizeof(uint64_t), 8, "release label"));
	if (!release_label) { RC_LOG("FAIL: release_label allocate"); return fail(); }
	*release_label = label_active;
	RC_LOG("create: release label OK");

	RC_LOG("create: sigscan sceVideoOutGet...");
	auto sceVideoOutGet_addr = sceVideoOutGet_sig.sigscan("sceVideoOutGet", "libSceVideoOut.sprx");
	if (!sceVideoOutGet_addr)
	{
		LOG_ERROR("failed to find sceVideoOutGet address\n");
		RC_LOG("FAIL: sceVideoOutGet sigscan returned 0");
		return fail();
	}

	sceVideoOutGet_addr = liborbisutil::memory::read_offset(sceVideoOutGet_addr);

	RC_LOG("create: sigscan video_out_handle...");
	auto video_out_handle_addr = video_out_handle_sig.sigscan("video_out_handle", "libSceVideoOut.sprx");
	if (!video_out_handle_addr)
	{
		LOG_ERROR("failed to find video out handle address\n");
		RC_LOG("FAIL: video_out_handle sigscan returned 0");
		return fail();
	}
	RC_LOG("create: sigscans found both");

	video_out_handle_addr = liborbisutil::memory::read_offset(video_out_handle_addr);

#if defined(SCE_VIDEO_OUT_GET_OFFSET) && defined(SCE_VIDEO_OUT_HANDLE_OFFSET)
	auto videoOutBase = resolve::get_module_address("libSceVideoOut.sprx");
	auto sceVideoOutGet = (void*(*)(int))(videoOutBase + SCE_VIDEO_OUT_GET_OFFSET);
	video_out_handle = *(int*)(videoOutBase + SCE_VIDEO_OUT_HANDLE_OFFSET);
#else
	auto sceVideoOutGet = (void*(*)(int))sceVideoOutGet_addr;
	video_out_handle = *(int*)video_out_handle_addr;
#endif

	RC_LOG("create: sigscans OK, waiting for video out handle (retry up to 20s)...");
	auto video_out = sceVideoOutGet(video_out_handle);
	for (int attempt = 0; !video_out && attempt < 40; ++attempt)
	{
		sceKernelUsleep(500000); // 500 ms
		// Re-read the handle global — the game fills it during startup.
		video_out_handle = *(int*)video_out_handle_addr;
		video_out = sceVideoOutGet(video_out_handle);
	}
	if(!video_out)
	{
		LOG_ERROR("failed to get video out info\n");
		RC_LOG("FAIL: sceVideoOutGet returned null after retries");
		return fail();
	}
	RC_LOG("create: video out ready");

	video_out_info = *(SceVideoOutBuffers**)video_out;
	RC_LOG("create: got video_out_info");

	// Count registered video buffers, BOUNDED to the 5 slots in the struct. The
	// old unbounded loop could read past buffers[5] if no slot was zero ->
	// invalid memory -> crash. Retry for a while: on some titles the video-out
	// handle exists before the game registers its framebuffers, so an early read
	// yields 0 buffers even though they appear moments later.
	int buffer_count = 0;
	constexpr int kMaxBuffers = (int)(sizeof(video_out_info->buffers) / sizeof(video_out_info->buffers[0]));
	for (int attempt = 0; attempt < 20; ++attempt) {
		buffer_count = 0;
		while (buffer_count < kMaxBuffers) {
			auto buffer = video_out_info->buffers[buffer_count].videoBuffer;
			if (buffer == 0)
				break;
			buffer_count++;
		}
		if (buffer_count > 0)
			break;
		sceKernelUsleep(500000); // 500 ms
		video_out_info = *(SceVideoOutBuffers**)video_out; // re-read in case the pointer changed
	}

	target_count = std::min(buffer_count, 3);
	char _rcbuf[96];
	snprintf(_rcbuf, sizeof(_rcbuf), "create: target_count=%d", target_count); RC_LOG(_rcbuf);

	// No framebuffers => create_contexts() makes zero contexts and the first
	// flip dereferences frame_contexts[0] (null). Bail out cleanly instead of
	// installing hooks we can't service.
	if (target_count <= 0) {
		RC_LOG("FAIL: target_count=0, no framebuffers - aborting");
		return fail();
	}

	if (!create_device())
	{
		RC_LOG("FAIL: create_device() returned false");
		return fail();
	}
	RC_LOG("create: create_device OK");

	create_render_targets();
	create_contexts();
	create_event_queue();
	RC_LOG("create: targets/contexts/eventqueue created");

	current_lw_context = context;
	prev_frame_index = 0;
	curr_frame_index = 0;
	curr_frame_context = frame_contexts[0];
	prev_frame_context = frame_contexts[target_count > 1 ? 1 : 0];
	RC_LOG("create: frame contexts assigned");

	if (flags & FunctionImGui)
	{
		ImGui::SetAllocatorFunctions(allocMem, freeMem, nullptr);
		RC_LOG("create: imgui allocator funcs set");

		ImGui::CreateContext();
		imguiCreated = true;
		RC_LOG("create: imgui context created");
		ImGui_ImplOrbis_Init();
		RC_LOG("create: imgui orbis init OK");

		ImGui_ImplGnm_Init(load_fonts_cb);
		RC_LOG("create: imgui gnm init OK");
	}

	render_context::flags |= StateRunning;
	RC_LOG("create: state running");

	const char* gnm_driver_libraries[] = {
		"libSceGnmDriverForNeoMode.sprx",
		"libSceGnmDriver.sprx",
	};

	bool is_gnm_driver_loaded = false;
	bool is_sce_video_out_loaded = false;

	auto gnm_driver_library = sceKernelIsNeoMode() ? gnm_driver_libraries[0] : gnm_driver_libraries[1];
	auto driver_handle = sceKernelLoadStartModule(gnm_driver_library, 0, nullptr, 0, nullptr, nullptr);
	if (driver_handle < 0)
	{
		LOG_ERROR("failed to load driver library: 0x%08X\n", driver_handle);
	}
	else
	{
		is_gnm_driver_loaded = true;
	}

	auto sce_video_out_handle = sceKernelLoadStartModule("libSceVideoOut.sprx", 0, nullptr, 0, nullptr, nullptr);
	if (sce_video_out_handle < 0)
	{
		LOG_ERROR("failed to load sce video out library: 0x%08X\n", sce_video_out_handle);
	}
	else
	{
		is_sce_video_out_loaded = true;
	}

	if (!is_gnm_driver_loaded || !is_sce_video_out_loaded)
	{
		snprintf(_rcbuf, sizeof(_rcbuf), "FAIL: gnm_loaded=%d videoout_loaded=%d",
		         is_gnm_driver_loaded ? 1 : 0, is_sce_video_out_loaded ? 1 : 0); RC_LOG(_rcbuf);
		return fail();
	}
	RC_LOG("create: gnm driver + videoout modules loaded");

	if (is_gnm_driver_loaded)
	{
		if (render_context::flags & HookFlip)
		{
			detour_manager.create("sceGnmSubmitAndFlipCommandBuffers", gnm_driver_library, "sceGnmSubmitAndFlipCommandBuffers", sceGnmSubmitAndFlipCommandBuffers_h);

			sceGnmSubmitAndFlipCommandBuffer_d = *detour_manager.get("sceGnmSubmitAndFlipCommandBuffers");
			sceGnmSubmitAndFlipCommandBuffer_d.enable();
			RC_LOG("create: flip detour enabled");
		}

		if (render_context::flags & HookFlipForWorkload)
		{
			detour_manager.create("sceGnmSubmitAndFlipCommandBuffersForWorkload", gnm_driver_library, "sceGnmSubmitAndFlipCommandBuffersForWorkload", sceGnmSubmitAndFlipCommandBuffersForWorkload_h);

			sceGnmSubmitAndFlipCommandBufferForWorkload_d = *detour_manager.get("sceGnmSubmitAndFlipCommandBuffersForWorkload");
			sceGnmSubmitAndFlipCommandBufferForWorkload_d.enable();
			RC_LOG("create: workload detour enabled");
		}
	}

	if (is_sce_video_out_loaded)
	{
		if (render_context::flags & HookFlipVideoOut)
		{
			detour_manager.create("sceVideoOutSubmitFlip", "libSceVideoOut.sprx", "sceVideoOutSubmitFlip", sceVideoOutSubmitFlip_h, false);

			sceVideoOutSubmitFlip_d = *detour_manager.get("sceVideoOutSubmitFlip");
			sceVideoOutSubmitFlip_d.enable();
			RC_LOG("create: videoout detour enabled");
		}
	}

	RC_LOG("create: RETURN true");
	return true;
}

void render_context::release()
{
	if (!is_initialized())
	{
		return;
	}

	if (flags & StateDestroying)
		return;

	flags |= StateDestroying;

	release_hooks();
	clear_submits();

	// release any flags (imgui)
	// ...
	//
	if (flags & FunctionImGui)
	{
		LOG_INFO("destroying imgui context\n");

		ImGui_ImplGnm_Shutdown();
		ImGui_ImplOrbis_Shutdown();
		ImGui::DestroyContext();
	}

	// release all resources
	release_device();
	release_render_targets();
	release_event_queue();
	release_contexts();
	release_garlic_allocator();
	release_onion_allocator();

	LOG_INFO("render context cleanup done!\n");
}

bool render_context::begin_frame(int flip_index)
{
	if (!is_initialized())
	{
		RC_LOG("FAIL: begin_frame (context not initialized)");
		return false;
	}

	if (flags & StateDestroying)
	{
		RC_LOG("FAIL: begin_frame (context destroying)");
		return false;
	}


	dcb_frame_ready = false;

	prev_frame_index = curr_frame_index;
	curr_frame_index = flip_index;
	curr_frame_context = frame_contexts[curr_frame_index];
	prev_frame_context = frame_contexts[prev_frame_index];
	current_lw_context = curr_frame_context->context;

	*curr_frame_context->context_label = label_active;

	current_lw_context->reset();
	current_lw_context->initializeDefaultHardwareState();
	current_lw_context->initializeToDefaultContextState();

	current_lw_context->pushMarker("Frame Start");

	current_lw_context->setRenderTarget(0, curr_frame_context->target);
	current_lw_context->setRenderTargetMask(0xF);

	current_lw_context->setDepthRenderTarget(nullptr);

	current_lw_context->setScreenScissor(0, 0, video_out_info->width, video_out_info->height);
	current_lw_context->setupScreenViewport(0, 0, video_out_info->width, video_out_info->height, 0.5f, 0.5f);

	current_lw_context->popMarker();

	return true;
}
void render_context::update_frame()
{
	if (!is_initialized())
	{
		return;
	}

	if (flags & StateDestroying)
		return;

	if (flags & FunctionImGui)
	{
		ImGui_ImplOrbis_NewFrame();
		ImGui_ImplGnm_NewFrame();
		ImGui::NewFrame();

		if (flags & FunctionRenderDebug)
		{
			auto last_frame_time = debug_ctx.last_frame_time;
			auto current_time = sceKernelGetProcessTime();
			float delta_time = current_time - last_frame_time;
			debug_ctx.last_frame_time = current_time;

			float frame_time = delta_time / 1000.0f;
			float fps = 1000.0f / frame_time;

			ImGui::Begin("Render Info");
			ImGui::Text("Framerate: %.2f", ImGui::GetIO().Framerate);
			ImGui::Text("Frame Time: %.2f ms", frame_time);
			ImGui::Text("FPS: %.1f", fps);

			ImGui::Text("Frame Index: %d", curr_frame_index);

			if (sce::Gnm::isRazorLoaded()) 
			{
				if (ImGui::Button("Dump DCB"))
				{
					dump_dcb = true;
				}
			}

			ImGui::BeginGroup();
			{
				// display video info
				ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.4f, 0.7f, 1.0f, 1.0f));
				ImGui::Text("Video Info:");
				ImGui::Text("Width: %dx%d", video_out_info->width, video_out_info->height);
				ImGui::Text("Format Bits: 0x%X", video_out_info->formatBits);
				ImGui::PopStyleColor();
			}
			ImGui::EndGroup();

			ImGui::End();
		}
	}
}

void render_context::end_frame()
{
	if (!is_initialized())
	{
		return;
	}

	if (flags & StateDestroying)
		return;

	if (flags & FunctionImGui)
	{
		ImGui::Render();
		ImGui_ImplGnm_RenderDrawData(ImGui::GetDrawData(), current_lw_context);
	}

	if (flags & InjectDCB)
	{
		// Write the label so stall() can detect completion
		current_lw_context->writeAtEndOfPipeWithInterrupt(sce::Gnm::kEopFlushCbDbCaches, sce::Gnm::kEventWriteDestMemory, (void*)curr_frame_context->context_label, sce::Gnm::kEventWriteSource64BitsImmediate,
			label_free, sce::Gnm::kCacheActionNone, sce::Gnm::kCachePolicyLru);

		// prepareFlip packet must be last in the DCB — the driver scans for it
		current_lw_context->prepareFlipWithEopInterrupt(sce::Gnm::kEopFlushCbDbCaches, sce::Gnm::kCacheActionNone);

		// Signal that this frame's DCB is fully recorded and safe to inject
		dcb_frame_ready = true;

		// No submit — the hook will inject this DCB into the game's batch
	}
	else if (flags & SubmitSelf)
	{
		current_lw_context->writeAtEndOfPipe(sce::Gnm::kEopFlushCbDbCaches, sce::Gnm::kEventWriteDestMemory, (void*)curr_frame_context->context_label, sce::Gnm::kEventWriteSource64BitsImmediate,
			label_free, sce::Gnm::kCacheActionNone, sce::Gnm::kCachePolicyBypass);

		current_lw_context->submit();
		sce::Gnm::submitDone();
	}
	else
	{
		current_lw_context->writeAtEndOfPipeWithInterrupt(sce::Gnm::kEopFlushCbDbCaches, sce::Gnm::kEventWriteDestMemory, (void*)curr_frame_context->context_label, sce::Gnm::kEventWriteSource64BitsImmediate,
			label_free, sce::Gnm::kCacheActionNone, sce::Gnm::kCachePolicyLru);

		current_lw_context->submit();
	}
}

bool render_context::pending_dcb()
{
	return dcb_frame_ready && current_lw_context != nullptr;
}

void render_context::submit_pending_dcb()
{
	// Some titles flip through sceVideoOutSubmitFlip, where our DCB cannot be
	// injected into the game's batch. Submit it ourselves without a prepareFlip
	// packet so we do not fight the game's own flip.
	if (!pending_dcb()) return;
	dcb_frame_ready = false;
	if (curr_frame_context) {
		current_lw_context->writeAtEndOfPipe(sce::Gnm::kEopFlushCbDbCaches,
			sce::Gnm::kEventWriteDestMemory, (void*)curr_frame_context->context_label,
			sce::Gnm::kEventWriteSource64BitsImmediate, label_free,
			sce::Gnm::kCacheActionNone, sce::Gnm::kCachePolicyBypass);
	}
	current_lw_context->submit();
	sce::Gnm::submitDone();
}

void render_context::stall()
{
	while (static_cast<uint64_t>(*curr_frame_context->context_label) != label_free)
		eop_event_queue.wait();
}

void render_context::advance_frame()
{
	prev_frame_index = curr_frame_index;
	curr_frame_index = (curr_frame_index + 1) % target_count;

	prev_frame_context = frame_contexts[prev_frame_index];
	curr_frame_context = frame_contexts[curr_frame_index];
}

texture render_context::create_texture(const std::string& file, bool should_use_cache)
{
	texture tex(file, should_use_cache);
	textures.push_back(tex);

	return tex;
}

int render_context::get_target_count()
{
	return target_count;
}
bool render_context::is_target_srgb()
{
	return target_is_srgb;
}
bool render_context::is_initialized()
{
	return flags & StateRunning;
}

void render_context::dump_render_targets()
{
	for (size_t i = 0; i < render_targets.size(); i++)
	{
		auto& target = render_targets[i];
		LOG_INFO("Render Target %d:\n", i);
		LOG_INFO("  Width: %d\n", target.getWidth());
		LOG_INFO("  Height: %d\n", target.getHeight());
		LOG_INFO("  Format: %d\n", target.getDataFormat());
		LOG_INFO("  Tile Mode: %d\n", target.getTileMode());
	}
}

bool render_context::create_garlic_allocator(size_t size)
{
	// Cold War consumes most low direct memory; try a range of upper bounds and
	// sizes so the overlay can still reserve a small GPU-backed region.
	static const size_t ends[] = {
		SCE_KERNEL_MAIN_DMEM_SIZE + (500u*1024u*1024u),
		SCE_KERNEL_MAIN_DMEM_SIZE + (1u*1024u*1024u*1024u),
		SCE_KERNEL_MAIN_DMEM_SIZE + (2u*1024u*1024u*1024u),
		0x1F0000000ULL
	};
	static const size_t sizes[] = { (25u*1024u*1024u), (8u*1024u*1024u), (4u*1024u*1024u), (2u*1024u*1024u) };
	for (size_t s : sizes)
	{
		for (size_t e : ends)
		{
			garlic_memory_allocator = new liborbisutil::memory::direct_memory_allocator(s, SCE_KERNEL_WC_GARLIC, "render context garlic", e);
			if (garlic_memory_allocator->initialised)
			{
				RC_LOG("create: garlic allocator OK");
				return true;
			}
			delete garlic_memory_allocator;
			garlic_memory_allocator = nullptr;
		}
	}
	auto buffer = liborbisutil::resolve::get_module_address<off_t*>("direct-memory-plugin.sprx", "garlic_address");
	if (buffer)
	{
		garlic_memory_allocator = new liborbisutil::memory::direct_memory_allocator(reinterpret_cast<void*>(*buffer), size, SCE_KERNEL_WC_GARLIC, "render context garlic");
		if (garlic_memory_allocator->initialised)
		{
			LOG_DEBUG("using existing garlic allocator from address\n");
			return true;
		}
	}
	return false;
}
bool render_context::create_onion_allocator(size_t size)
{
	static const size_t ends[] = {
		SCE_KERNEL_MAIN_DMEM_SIZE + (500u*1024u*1024u),
		SCE_KERNEL_MAIN_DMEM_SIZE + (1u*1024u*1024u*1024u),
		SCE_KERNEL_MAIN_DMEM_SIZE + (2u*1024u*1024u*1024u),
		0x1F0000000ULL
	};
	static const size_t sizes[] = { (25u*1024u*1024u), (8u*1024u*1024u), (4u*1024u*1024u), (2u*1024u*1024u) };
	for (size_t s : sizes)
	{
		for (size_t e : ends)
		{
			onion_memory_allocator = new liborbisutil::memory::direct_memory_allocator(s, SCE_KERNEL_WB_ONION, "render context onion", e);
			if (onion_memory_allocator->initialised)
			{
				RC_LOG("create: onion allocator OK");
				return true;
			}
			delete onion_memory_allocator;
			onion_memory_allocator = nullptr;
		}
	}
	auto buffer = liborbisutil::resolve::get_module_address<off_t*>("direct-memory-plugin.sprx", "onion_address");
	if (buffer)
	{
		onion_memory_allocator = new liborbisutil::memory::direct_memory_allocator(reinterpret_cast<void*>(*buffer), size, SCE_KERNEL_WB_ONION, "render context onion");
		if (onion_memory_allocator->initialised)
		{
			LOG_DEBUG("using existing onion allocator from address\n");
			return true;
		}
	}
	return false;
}
bool render_context::create_device()
{
	auto device = new sce::Gnmx::LightweightGfxContext();

	// Cold War leaves little direct memory: size the two command buffers to
	// fit whatever onion allocator we managed to reserve (as small as 2 MB).
	size_t avail = onion_memory_allocator ? onion_memory_allocator->current_size : 0;
	size_t k_command_buffer_size = (256u*1024u);
	if (avail >= (12u*1024u*1024u))     k_command_buffer_size = (4u*1024u*1024u);
	else if (avail >= (6u*1024u*1024u)) k_command_buffer_size = (2u*1024u*1024u);
	else if (avail >= (3u*1024u*1024u)) k_command_buffer_size = (1u*1024u*1024u);
	else                                 k_command_buffer_size = (256u*1024u);
	const uint32_t k_num_batches = 24;
	const uint32_t resource_buffer_size = sce::Gnmx::LightweightConstantUpdateEngine::computeResourceBufferSize(sce::Gnmx::LightweightConstantUpdateEngine::kResourceBufferGraphics, k_num_batches);

	void* draw_command_buffer = onion_memory_allocator->allocate(k_command_buffer_size, 4, "draw command buffer");
	if (!draw_command_buffer)
	{
		RC_LOG("FAIL: draw command buffer allocate");
		LOG_ERROR("failed to allocate draw command buffer\n");
		return false;
	}

	// BUG FIX: the CUE is told resource_buffer_size bytes, so the allocation
	// must be at least that big. The old code allocated k_command_buffer_size
	// (4 MB originally) which hid this; with 256 KB buffers the CUE overflowed
	// into adjacent memory -> garbage/static colors when the GUI draws.
	size_t resource_alloc = (size_t)resource_buffer_size + 4096;
	if (resource_alloc < k_command_buffer_size) resource_alloc = k_command_buffer_size;
	void* resource_buffer = onion_memory_allocator->allocate(resource_alloc, 4, "resource buffer");
	if (!resource_buffer)
	{
		RC_LOG("FAIL: resource buffer allocate");
		LOG_ERROR("failed to allocate resource buffer\n");
		return false;
	}

	device->init(draw_command_buffer, k_command_buffer_size, resource_buffer, resource_buffer_size, nullptr);

	context = device;

	return true;
}
bool render_context::create_render_targets()
{
	render_targets.resize(get_target_count());

	for (int i = 0; i < get_target_count(); i++)
	{
		auto buffer = video_out_info->buffers[i].videoBuffer;
		auto format = sce::Gnm::kDataFormatR8G8B8A8UnormSrgb;

		target_is_srgb = true;

		switch (video_out_info->formatBits)
		{
		case 0x80000000:
			format = sce::Gnm::kDataFormatB8G8R8A8UnormSrgb;
			target_is_srgb = true;
			break;
		case 0x88000000:
		case 0x88740000: // A2R10G10B10 BT2020 PQ (HDR10) - same 10-bit layout
			format = sce::Gnm::kDataFormatB10G10R10A2Unorm;
			target_is_srgb = false;
			break;
		}

		auto& target = render_targets[i];
		sce::Gnm::RenderTarget rt;
		sce::Gnm::TileMode tileMode;
		sce::GpuAddress::computeSurfaceTileMode(sce::Gnm::getGpuMode(), &tileMode, sce::GpuAddress::kSurfaceTypeColorTargetDisplayable, format, 1);

		sce::Gnm::RenderTargetSpec spec;
		spec.init();
		spec.m_width = video_out_info->width;
		spec.m_height = video_out_info->height;
		spec.m_pitch = 0;
		spec.m_numSlices = 1;
		spec.m_colorFormat = format;
		spec.m_colorTileModeHint = tileMode;
		spec.m_minGpuMode = sce::Gnm::getGpuMode();
		spec.m_numSamples = sce::Gnm::kNumSamples1;
		spec.m_numFragments = sce::Gnm::kNumFragments1;
		rt.init(&spec);
		rt.setBaseAddress(buffer);

		target = rt;
	}

	return true;
}
bool render_context::create_event_queue()
{
	eop_event_queue.create("render context eop event queue");
	sce::Gnm::addEqEvent(eop_event_queue.equeue, sce::Gnm::kEqEventGfxEop, nullptr);

	return true;
}
bool render_context::create_contexts()
{
	for (int i = 0; i < target_count; i++)
	{
		auto frame = new frame_context();
		frame->context = context;
		frame->target = &render_targets[i];

		frame->context_label = reinterpret_cast<volatile uint64_t*>(garlic_memory_allocator->allocate(sizeof(uint64_t), 8, "context label"));
		*frame->context_label = label_free;

		frame_contexts[i] = frame;
	}

	prev_frame_context = frame_contexts[0];
	curr_frame_context = frame_contexts[target_count > 1 ? 1 : 0];

	return true;
}

void render_context::clear_submits()
{
	context->writeAtEndOfPipe(sce::Gnm::kEopCbDbReadsDone, sce::Gnm::kEventWriteDestMemory, (void*)release_label, sce::Gnm::kEventWriteSource64BitsImmediate, label_free, sce::Gnm::kCacheActionNone, sce::Gnm::kCachePolicyBypass);
	context->submit();

	// wait for the release label to be written
	while (*release_label != label_free)
	{
	}

	garlic_memory_allocator->free((void*)release_label);
}

void render_context::release_hooks()
{
	detour_manager.clear();
}
void render_context::release_garlic_allocator()
{
	if (garlic_memory_allocator)
	{
			delete garlic_memory_allocator;
			garlic_memory_allocator = nullptr;
		LOG_DEBUG("garlic memory allocator released\n");
	}
}
void render_context::release_onion_allocator()
{
	if (onion_memory_allocator)
	{
			delete onion_memory_allocator;
			onion_memory_allocator = nullptr;

		LOG_DEBUG("onion memory allocator released\n");
	}
}
void render_context::release_device()
{
	if (context)
	{
		delete context;

		LOG_DEBUG("device released\n");
	}
}
void render_context::release_render_targets()
{
	render_targets.clear();
}
void render_context::release_event_queue()
{
	eop_event_queue.release();
	LOG_DEBUG("event queue released\n");

}
void render_context::release_contexts()
{
	LOG_DEBUG("contexts released\n");

	prev_frame_context = nullptr;
	curr_frame_context = nullptr;

	for (auto& frame : frame_contexts)
	{
		if (frame)
		{
			garlic_memory_allocator->free((void*)frame->context_label);

			delete frame;
			frame = nullptr;
		}
	}
}

void render_context::dump()
{
	LOG_INFO("dumping render context state...\n");
	for (int i = 0; i < target_count; i++)
	{
		auto frame = frame_contexts[i];
		LOG_INFO("Frame Context %d:\n", i);
		LOG_INFO("  Target: %p\n", frame->target);
		LOG_INFO("  Context Label: %p (Value: %llu)\n", frame->context_label, static_cast<uint64_t>(*frame->context_label));
	}
	LOG_INFO("Render Targets:\n");
	for (int i = 0; i < get_target_count(); i++)
	{
		auto& target = render_targets[i];
		LOG_INFO("  Target %d: Width: %d, Height: %d, Format: 0x%X\n", i, target.getWidth(), target.getHeight(), target.getDataFormat());
	}

	if (sce::Gnm::isRazorLoaded())
	{
		LOG_INFO("Razor is loaded. Dumping DCB...\n");

		void* dcb_gpu_addr = (void*)current_lw_context->m_dcb.m_beginptr;
		auto size_in_dwords = (uint32_t)((size_t)current_lw_context->m_dcb.m_cmdptr - (size_t)current_lw_context->m_dcb.m_beginptr);
		sce::Gnm::captureImmediate("/data/gpu_capture.rzsr", 1, &dcb_gpu_addr, &size_in_dwords, nullptr, nullptr);
	}

	LOG_INFO("Render context dump complete.\n");

	dump_dcb = false;
}

