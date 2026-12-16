/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * amd_metal_check: does the Metal plugin's Vulkan path work on an AMD card family? Run under Mesa's no-op drm-shim
 * (AMDGPU_GPU_ID=<chip>), so RADV and its ACO compiler run on the CPU against that chip's real device info.
 *
 *   amd_metal_check caps
 *       prints the Vulkan version, features, extensions and limits the plugin depends on, one "CAP key value" line
 *       each (the shell side turns them into the Metal claims the plugin would make, and what is missing)
 *   amd_metal_check compile <list file> <start index>
 *       for every SPIR-V module in the list (from <start>), builds a real VkPipeline for each of its entry points:
 *       compute through vkCreateComputePipelines; vertex as a graphics pipeline with rasterizer discard; fragment
 *       behind a minimal pass-through vertex shader. The pipeline layout is built from the module's own SPIR-V
 *       (descriptor set/binding and type of every resource; one push-constant range of the device's maximum), so a
 *       module compiles exactly as written. Nothing executes. Prints "BEGIN <i> <path>" before each module and
 *       "MOD <i> <stage> OK|FAIL|SKIP <reason>" per entry point, flushed, so a crash inside the compiler is caught
 *       by the caller (the last BEGIN without a MOD is the module that crashed) and the run resumes after it.
 *
 * The modules are the NullMoth translator's output (AIR -> SPIR-V), from a Metal app's shader cache.
 * Builds for x86_64 macOS against the Vulkan loader; no GPU, no kernel driver.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>

#define MAXSET 8
#define MAXBIND 1024
#define RUNTIME_COUNT 1024      /* descriptor count for runtime arrays: enough for any index the shader can name */

static VkInstance inst;
static VkPhysicalDevice pdev;
static VkDevice dev;
static VkPhysicalDeviceProperties props;
static VkPhysicalDeviceFeatures2 f2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
static VkPhysicalDeviceVulkan11Features f11 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES };
static VkPhysicalDeviceVulkan12Features f12 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES };
static VkPhysicalDeviceVulkan13Features f13 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES };
static VkPhysicalDeviceMutableDescriptorTypeFeaturesEXT fmut = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MUTABLE_DESCRIPTOR_TYPE_FEATURES_EXT };
static VkPhysicalDeviceMeshShaderFeaturesEXT fmesh = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_FEATURES_EXT };
static VkPhysicalDeviceFragmentShaderBarycentricFeaturesKHR fbary = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_BARYCENTRIC_FEATURES_KHR };
static VkPhysicalDeviceRayQueryFeaturesKHR frq = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR };
static VkPhysicalDeviceAccelerationStructureFeaturesKHR fas = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR };
static VkPhysicalDeviceExtendedDynamicState3FeaturesEXT fdyn3 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_3_FEATURES_EXT };
static VkPhysicalDeviceCooperativeMatrixFeaturesKHR fcm = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_FEATURES_KHR };
static VkExtensionProperties *exts;
static uint32_t next;

static int has_ext(const char *n)
{
	for (uint32_t i = 0; i < next; i++)
		if (!strcmp(exts[i].extensionName, n))
			return 1;
	return 0;
}

/* the feature chain: core 1.1-1.3 plus the extension features the plugin uses, each only when advertised */
static void chain(void)
{
	void **tail = &f2.pNext;
#define LINK(s) do { *tail = &(s); tail = &(s).pNext; } while (0)
	if (props.apiVersion >= VK_API_VERSION_1_2) {
		LINK(f11);
		LINK(f12);
	}
	if (props.apiVersion >= VK_API_VERSION_1_3)
		LINK(f13);
	if (has_ext("VK_EXT_mutable_descriptor_type")) LINK(fmut);
	if (has_ext("VK_EXT_mesh_shader")) LINK(fmesh);
	if (has_ext("VK_KHR_fragment_shader_barycentric")) LINK(fbary);
	if (has_ext("VK_KHR_ray_query")) LINK(frq);
	if (has_ext("VK_KHR_acceleration_structure")) LINK(fas);
	if (has_ext("VK_EXT_extended_dynamic_state3")) LINK(fdyn3);
	if (has_ext("VK_KHR_cooperative_matrix")) LINK(fcm);
#undef LINK
}

static int setup(int make_device)
{
	VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO, NULL, "amd_metal_check", 1, NULL, 0, VK_API_VERSION_1_3 };
	VkInstanceCreateInfo ici = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, NULL, 0, &app, 0, NULL, 0, NULL };
	uint32_t n = 1;
	VkResult r;

	if ((r = vkCreateInstance(&ici, NULL, &inst)) != VK_SUCCESS) { printf("ERROR vkCreateInstance %d\n", r); return 1; }
	if (vkEnumeratePhysicalDevices(inst, &n, &pdev) < 0 || n == 0) { printf("ERROR no physical device\n"); return 1; }
	vkGetPhysicalDeviceProperties(pdev, &props);
	vkEnumerateDeviceExtensionProperties(pdev, NULL, &next, NULL);
	exts = calloc(next ? next : 1, sizeof(*exts));
	vkEnumerateDeviceExtensionProperties(pdev, NULL, &next, exts);
	chain();
	vkGetPhysicalDeviceFeatures2(pdev, &f2);
	if (!make_device)
		return 0;
	{
		/* every advertised extension except the two that conflict with core or each other */
		const char **names = calloc(next ? next : 1, sizeof(*names));
		uint32_t k = 0;
		float prio = 1.0f;
		VkDeviceQueueCreateInfo q = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, NULL, 0, 0, 1, &prio };
		VkDeviceCreateInfo dci = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &f2, 0, 1, &q, 0, NULL, 0, NULL, NULL };

		for (uint32_t i = 0; i < next; i++) {
			if (!strcmp(exts[i].extensionName, "VK_EXT_buffer_device_address") ||
			    !strcmp(exts[i].extensionName, "VK_AMD_negative_viewport_height"))
				continue;
			names[k++] = exts[i].extensionName;
		}
		dci.enabledExtensionCount = k;
		dci.ppEnabledExtensionNames = names;
		/* everything the device supports is enabled: the module may use any of it, as under the plugin */
		if ((r = vkCreateDevice(pdev, &dci, NULL, &dev)) != VK_SUCCESS) { printf("ERROR vkCreateDevice %d\n", r); return 1; }
	}
	return 0;
}

/* ---- caps ------------------------------------------------------------------------------------------------------ */
static int caps(void)
{
	VkPhysicalDeviceSubgroupProperties sg = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES };
	VkPhysicalDeviceProperties2 p2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &sg };
	const VkPhysicalDeviceLimits *L = &props.limits;
	static const char *const want_ext[] = {
		"VK_EXT_mutable_descriptor_type", "VK_EXT_mesh_shader", "VK_KHR_fragment_shader_barycentric",
		"VK_KHR_ray_query", "VK_KHR_acceleration_structure", "VK_EXT_extended_dynamic_state3",
		"VK_EXT_depth_clip_enable", "VK_EXT_memory_budget", "VK_KHR_cooperative_matrix", "VK_EXT_provoking_vertex",
		"VK_KHR_vertex_attribute_divisor", "VK_EXT_pipeline_robustness", "VK_EXT_external_memory_host",
		"VK_EXT_image_drm_format_modifier", "VK_EXT_sample_locations", "VK_EXT_calibrated_timestamps",
	};

	vkGetPhysicalDeviceProperties2(pdev, &p2);
	printf("CAP device %s\n", props.deviceName);
	printf("CAP api %u.%u.%u\n", VK_API_VERSION_MAJOR(props.apiVersion), VK_API_VERSION_MINOR(props.apiVersion),
	       VK_API_VERSION_PATCH(props.apiVersion));
	printf("CAP shaderInt64 %u\nCAP robustBufferAccess %u\nCAP imageCubeArray %u\nCAP samplerAnisotropy %u\n",
	       f2.features.shaderInt64, f2.features.robustBufferAccess, f2.features.imageCubeArray,
	       f2.features.samplerAnisotropy);
	printf("CAP tessellationShader %u\nCAP shaderFloat64 %u\nCAP independentBlend %u\nCAP sampleRateShading %u\n",
	       f2.features.tessellationShader, f2.features.shaderFloat64, f2.features.independentBlend,
	       f2.features.sampleRateShading);
	printf("CAP bufferDeviceAddress %u\nCAP descriptorIndexing %u\nCAP runtimeDescriptorArray %u\n",
	       f12.bufferDeviceAddress, f12.descriptorIndexing, f12.runtimeDescriptorArray);
	/* the plugin's bindless test (nvmtl_vk.c): all of these, or bindless and argument-buffer heaps are off */
	printf("CAP bindless %u\n", f12.descriptorIndexing && f12.runtimeDescriptorArray &&
	       f12.shaderSampledImageArrayNonUniformIndexing && f12.descriptorBindingPartiallyBound &&
	       f12.descriptorBindingSampledImageUpdateAfterBind && f12.descriptorBindingUpdateUnusedWhilePending &&
	       f12.shaderStorageImageArrayNonUniformIndexing && f12.shaderUniformTexelBufferArrayNonUniformIndexing &&
	       f12.shaderStorageTexelBufferArrayNonUniformIndexing && f12.descriptorBindingStorageImageUpdateAfterBind &&
	       f12.descriptorBindingUniformTexelBufferUpdateAfterBind &&
	       f12.descriptorBindingStorageTexelBufferUpdateAfterBind);
	printf("CAP shaderFloat16 %u\nCAP shaderInt8 %u\nCAP storageBuffer16BitAccess %u\nCAP storageBuffer8BitAccess %u\n",
	       f12.shaderFloat16, f12.shaderInt8, f11.storageBuffer16BitAccess, f12.storageBuffer8BitAccess);
	printf("CAP timelineSemaphore %u\nCAP vulkanMemoryModel %u\nCAP dynamicRendering %u\nCAP synchronization2 %u\n",
	       f12.timelineSemaphore, f12.vulkanMemoryModel, f13.dynamicRendering, f13.synchronization2);
	printf("CAP mutableDescriptorType %u\nCAP meshShader %u\nCAP fragmentShaderBarycentric %u\nCAP rayQuery %u\n",
	       fmut.mutableDescriptorType, fmesh.meshShader, fbary.fragmentShaderBarycentric, frq.rayQuery);
	printf("CAP accelerationStructure %u\nCAP dyn3PolygonMode %u\nCAP cooperativeMatrix %u\n",
	       fas.accelerationStructure, fdyn3.extendedDynamicState3PolygonMode, fcm.cooperativeMatrix);
	printf("CAP subgroupSize %u\nCAP subgroupOps 0x%x\nCAP subgroupStages 0x%x\n", sg.subgroupSize,
	       sg.supportedOperations, sg.supportedStages);
	printf("CAP maxPushConstantsSize %u\nCAP maxBoundDescriptorSets %u\nCAP maxPerStageResources %u\n",
	       L->maxPushConstantsSize, L->maxBoundDescriptorSets, L->maxPerStageResources);
	printf("CAP maxPerStageDescriptorSampledImages %u\nCAP maxPerStageDescriptorStorageBuffers %u\n",
	       L->maxPerStageDescriptorSampledImages, L->maxPerStageDescriptorStorageBuffers);
	printf("CAP maxComputeWorkGroupInvocations %u\nCAP maxComputeSharedMemorySize %u\nCAP maxColorAttachments %u\n",
	       L->maxComputeWorkGroupInvocations, L->maxComputeSharedMemorySize, L->maxColorAttachments);
	printf("CAP maxImageDimension2D %u\nCAP maxSamplerAnisotropy %g\nCAP maxVertexInputAttributes %u\n",
	       L->maxImageDimension2D, (double)L->maxSamplerAnisotropy, L->maxVertexInputAttributes);
	for (unsigned i = 0; i < sizeof(want_ext) / sizeof(want_ext[0]); i++)
		printf("CAP ext:%s %d\n", want_ext[i], has_ext(want_ext[i]));
	return 0;
}

/* ---- SPIR-V reflection ----------------------------------------------------------------------------------------- */
enum { OP_ENTRY = 15, OP_TYPE_IMAGE = 25, OP_TYPE_SAMPLER = 26, OP_TYPE_SAMPLED_IMAGE = 27, OP_TYPE_ARRAY = 28,
       OP_TYPE_RUNTIME_ARRAY = 29, OP_TYPE_STRUCT = 30, OP_TYPE_POINTER = 32, OP_CONSTANT = 43, OP_VARIABLE = 59,
       OP_DECORATE = 71, OP_TYPE_AS = 5341 };
enum { DEC_BLOCK = 2, DEC_BUFFERBLOCK = 3, DEC_BUILTIN = 11, DEC_LOCATION = 30, DEC_BINDING = 33, DEC_SET = 34 };
enum { SC_UNIFORMCONSTANT = 0, SC_INPUT = 1, SC_UNIFORM = 2, SC_OUTPUT = 3, SC_PUSHCONSTANT = 9, SC_STORAGEBUFFER = 12 };

struct idinfo {
	uint16_t op;
	uint32_t a, b, c;           /* type operands (pointer: storage, pointee; array: elem, len id; image: dim, sampled) */
	uint32_t value;             /* OpConstant */
	int32_t set, binding, location;
	uint8_t block, bufferblock, builtin;
};

struct entry { uint32_t model, id; char name[128]; };

struct module {
	const uint32_t *w;
	size_t n;
	uint32_t bound;
	struct idinfo *ids;
	struct entry ep[16];
	int nep;
	int push;                   /* a PushConstant variable exists */
	uint32_t types[MAXSET][MAXBIND];   /* bitmask of VkDescriptorType per (set, binding) */
	uint32_t count[MAXSET][MAXBIND];
	int maxset;
	int vs_inputs[32];          /* locations of vertex inputs */
	int nvsin;
	int fs_out_max;             /* highest fragment output location, -1 when none */
};

static int parse(struct module *m, const uint32_t *w, size_t n)
{
	size_t i = 5;

	memset(m, 0, sizeof(*m));
	if (n < 5 || w[0] != 0x07230203) return -1;
	m->w = w; m->n = n; m->bound = w[3];
	if (m->bound == 0 || m->bound > (1u << 22)) return -1;
	m->ids = calloc(m->bound, sizeof(*m->ids));
	for (uint32_t k = 0; k < m->bound; k++) { m->ids[k].set = -1; m->ids[k].binding = -1; m->ids[k].location = -1; }
	m->maxset = -1;
	m->fs_out_max = -1;
	while (i < n) {
		uint32_t wc = w[i] >> 16, op = w[i] & 0xFFFF;
		const uint32_t *o = &w[i + 1];

		if (wc == 0 || i + wc > n) return -1;
		switch (op) {
		case OP_ENTRY:
			if (m->nep < 16 && wc >= 4) {
				struct entry *e = &m->ep[m->nep++];
				e->model = o[0]; e->id = o[1];
				snprintf(e->name, sizeof(e->name), "%s", (const char *)&o[2]);
			}
			break;
		case OP_DECORATE:
			if (o[0] < m->bound) {
				struct idinfo *t = &m->ids[o[0]];
				if (o[1] == DEC_SET) t->set = (int32_t)o[2];
				else if (o[1] == DEC_BINDING) t->binding = (int32_t)o[2];
				else if (o[1] == DEC_LOCATION) t->location = (int32_t)o[2];
				else if (o[1] == DEC_BLOCK) t->block = 1;
				else if (o[1] == DEC_BUFFERBLOCK) t->bufferblock = 1;
				else if (o[1] == DEC_BUILTIN) t->builtin = 1;
			}
			break;
		case OP_TYPE_POINTER: case OP_TYPE_ARRAY:
			if (o[0] < m->bound) { m->ids[o[0]].op = (uint16_t)op; m->ids[o[0]].a = o[1]; m->ids[o[0]].b = o[2]; }
			break;
		case OP_TYPE_RUNTIME_ARRAY:
			if (o[0] < m->bound) { m->ids[o[0]].op = (uint16_t)op; m->ids[o[0]].a = o[1]; }
			break;
		case OP_TYPE_IMAGE:
			/* result, sampled type, Dim, Depth, Arrayed, MS, Sampled, Format */
			if (o[0] < m->bound) { m->ids[o[0]].op = (uint16_t)op; m->ids[o[0]].a = o[2]; m->ids[o[0]].b = o[6]; }
			break;
		case OP_TYPE_SAMPLER: case OP_TYPE_SAMPLED_IMAGE: case OP_TYPE_STRUCT: case OP_TYPE_AS:
			if (o[0] < m->bound) m->ids[o[0]].op = (uint16_t)op;
			break;
		case OP_CONSTANT:
			if (o[1] < m->bound) { m->ids[o[1]].op = (uint16_t)op; m->ids[o[1]].value = o[2]; }
			break;
		case OP_VARIABLE:
			if (o[1] < m->bound) { m->ids[o[1]].op = (uint16_t)op; m->ids[o[1]].a = o[0]; m->ids[o[1]].b = o[2]; }
			break;
		default:
			break;
		}
		i += wc;
	}
	return 0;
}

static VkDescriptorType desc_type(struct module *m, uint32_t sc, uint32_t t, uint32_t *count)
{
	*count = 1;
	while (t < m->bound && (m->ids[t].op == OP_TYPE_ARRAY || m->ids[t].op == OP_TYPE_RUNTIME_ARRAY)) {
		if (m->ids[t].op == OP_TYPE_ARRAY)
			*count *= (m->ids[t].b < m->bound && m->ids[m->ids[t].b].value) ? m->ids[m->ids[t].b].value : 1;
		else
			*count *= RUNTIME_COUNT;
		t = m->ids[t].a;
	}
	if (t >= m->bound) return VK_DESCRIPTOR_TYPE_MAX_ENUM;
	if (sc == SC_STORAGEBUFFER) return VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	if (sc == SC_UNIFORM) return m->ids[t].bufferblock ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
	switch (m->ids[t].op) {
	case OP_TYPE_SAMPLER: return VK_DESCRIPTOR_TYPE_SAMPLER;
	case OP_TYPE_SAMPLED_IMAGE: return VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	case OP_TYPE_AS: return VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
	case OP_TYPE_IMAGE:
		if (m->ids[t].a == 5)   /* Dim Buffer */
			return m->ids[t].b == 2 ? VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER : VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER;
		if (m->ids[t].a == 6)   /* Dim SubpassData */
			return VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT;
		return m->ids[t].b == 2 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
	default:
		return VK_DESCRIPTOR_TYPE_MAX_ENUM;
	}
}

static void reflect(struct module *m, uint32_t model)
{
	memset(m->types, 0, sizeof(m->types));
	memset(m->count, 0, sizeof(m->count));
	m->maxset = -1; m->push = 0; m->nvsin = 0; m->fs_out_max = -1;
	for (uint32_t id = 0; id < m->bound; id++) {
		struct idinfo *v = &m->ids[id];
		uint32_t sc, pt, cnt;
		VkDescriptorType dt;

		if (v->op != OP_VARIABLE) continue;
		sc = v->b;
		pt = v->a < m->bound ? m->ids[v->a].b : 0;     /* pointee */
		if (sc == SC_PUSHCONSTANT) { m->push = 1; continue; }
		if (sc == SC_INPUT && model == 0 && !v->builtin && v->location >= 0 && m->nvsin < 32) {
			m->vs_inputs[m->nvsin++] = v->location;
			continue;
		}
		if (sc == SC_OUTPUT && model == 4 && !v->builtin && v->location > m->fs_out_max) {
			m->fs_out_max = v->location;
			continue;
		}
		if (sc != SC_UNIFORMCONSTANT && sc != SC_UNIFORM && sc != SC_STORAGEBUFFER) continue;
		if (v->set < 0 || v->binding < 0 || v->set >= MAXSET || v->binding >= MAXBIND) continue;
		dt = desc_type(m, sc, pt, &cnt);
		if (dt == VK_DESCRIPTOR_TYPE_MAX_ENUM) continue;
		m->types[v->set][v->binding] |= 1u << (dt <= 10 ? dt : 11);  /* 11 = acceleration structure */
		if (cnt > m->count[v->set][v->binding]) m->count[v->set][v->binding] = cnt;
		if (v->set > m->maxset) m->maxset = v->set;
	}
}

static VkDescriptorType bit_type(int b) { return b == 11 ? VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR : (VkDescriptorType)b; }

/* the pipeline layout the module itself asks for; several types on one binding become a mutable descriptor */
static VkResult make_layout(struct module *m, VkPipelineLayout *pl, VkDescriptorSetLayout *sl, int *nsl, char *why, size_t nw)
{
	static VkDescriptorSetLayoutBinding b[MAXBIND];
	static VkMutableDescriptorTypeListEXT ml[MAXBIND];
	static VkDescriptorType mtypes[MAXBIND][8];
	VkResult r = VK_SUCCESS;
	VkPushConstantRange pr = { VK_SHADER_STAGE_ALL, 0, props.limits.maxPushConstantsSize };

	*nsl = m->maxset + 1;
	for (int s = 0; s < *nsl; s++) {
		uint32_t nb = 0;
		int mutable_used = 0;
		VkMutableDescriptorTypeCreateInfoEXT mci = { VK_STRUCTURE_TYPE_MUTABLE_DESCRIPTOR_TYPE_CREATE_INFO_EXT };
		VkDescriptorSetLayoutCreateInfo lci = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };

		for (int k = 0; k < MAXBIND; k++) {
			uint32_t t = m->types[s][k];
			int first = -1, ntypes = 0;

			if (!t) continue;
			for (int bit = 0; bit < 12; bit++)
				if (t & (1u << bit)) { if (first < 0) first = bit; ntypes++; }
			b[nb] = (VkDescriptorSetLayoutBinding){ (uint32_t)k, bit_type(first), m->count[s][k], VK_SHADER_STAGE_ALL, NULL };
			ml[nb] = (VkMutableDescriptorTypeListEXT){ 0, NULL };
			if (ntypes > 1 && fmut.mutableDescriptorType) {
				uint32_t c = 0;
				for (int bit = 0; bit < 11 && c < 8; bit++)
					if ((t & (1u << bit)) && bit != VK_DESCRIPTOR_TYPE_SAMPLER &&
					    bit != VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER && bit != VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT)
						mtypes[nb][c++] = (VkDescriptorType)bit;
				if (c > 1) {
					b[nb].descriptorType = VK_DESCRIPTOR_TYPE_MUTABLE_EXT;
					ml[nb] = (VkMutableDescriptorTypeListEXT){ c, mtypes[nb] };
					mutable_used = 1;
				}
			}
			nb++;
		}
		lci.bindingCount = nb;
		lci.pBindings = b;
		if (mutable_used) { mci.mutableDescriptorTypeListCount = nb; mci.pMutableDescriptorTypeLists = ml; lci.pNext = &mci; }
		r = vkCreateDescriptorSetLayout(dev, &lci, NULL, &sl[s]);
		if (r != VK_SUCCESS) { snprintf(why, nw, "set %d layout (%u bindings) vk=%d", s, nb, r); return r; }
	}
	{
		VkPipelineLayoutCreateInfo pli = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, (uint32_t)*nsl, sl,
						    m->push ? 1u : 0u, &pr };
		r = vkCreatePipelineLayout(dev, &pli, NULL, pl);
		if (r != VK_SUCCESS) snprintf(why, nw, "pipeline layout vk=%d", r);
	}
	return r;
}

/* void main() { gl_Position = vec4(0); } as SPIR-V 1.0, hand-assembled: the vertex stage under a lone fragment shader */
static const uint32_t passthrough_vs[] = {
	0x07230203, 0x00010000, 0, 10, 0,
	0x00020011, 1,                                  /* OpCapability Shader */
	0x0003000E, 0, 1,                               /* OpMemoryModel Logical GLSL450 */
	0x0006000F, 0, 1, 0x6E69616D, 0x00000000, 2,    /* OpEntryPoint Vertex %1 "main" %2 */
	0x00040047, 2, 11, 0,                           /* OpDecorate %2 BuiltIn Position */
	0x00020013, 3,                                  /* %3 = OpTypeVoid */
	0x00030021, 4, 3,                               /* %4 = OpTypeFunction %3 */
	0x00030016, 5, 32,                              /* %5 = OpTypeFloat 32 */
	0x00040017, 6, 5, 4,                            /* %6 = OpTypeVector %5 4 */
	0x00040020, 7, 3, 6,                            /* %7 = OpTypePointer Output %6 */
	0x0004003B, 7, 2, 3,                            /* %2 = OpVariable %7 Output */
	0x0003002E, 6, 8,                               /* %8 = OpConstantNull %6 */
	0x00050036, 3, 1, 0, 4,                         /* %1 = OpFunction %3 None %4 */
	0x000200F8, 9,                                  /* %9 = OpLabel */
	0x0003003E, 2, 8,                               /* OpStore %2 %8 */
	0x000100FD,                                     /* OpReturn */
	0x00010038,                                     /* OpFunctionEnd */
};

static VkRenderPass render_pass(int ncolor)
{
	static VkRenderPass cache[9];
	VkAttachmentDescription a[8];
	VkAttachmentReference ref[8];

	if (ncolor < 1) ncolor = 1;
	if (ncolor > 8) ncolor = 8;
	if (cache[ncolor]) return cache[ncolor];
	for (int i = 0; i < ncolor; i++) {
		a[i] = (VkAttachmentDescription){ 0, VK_FORMAT_R8G8B8A8_UNORM, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_DONT_CARE,
			VK_ATTACHMENT_STORE_OP_STORE, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE,
			VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
		ref[i] = (VkAttachmentReference){ (uint32_t)i, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
	}
	{
		VkSubpassDescription sp = { 0, VK_PIPELINE_BIND_POINT_GRAPHICS, 0, NULL, (uint32_t)ncolor, ref, NULL, NULL, 0, NULL };
		VkRenderPassCreateInfo rci = { VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, NULL, 0, (uint32_t)ncolor, a, 1, &sp, 0, NULL };
		vkCreateRenderPass(dev, &rci, NULL, &cache[ncolor]);
	}
	return cache[ncolor];
}

static VkResult graphics(VkShaderModule vs, const char *vsname, VkShaderModule fs, const char *fsname,
			 struct module *m, VkPipelineLayout pl)
{
	VkPipelineShaderStageCreateInfo st[2] = {
		{ VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, vsname, NULL },
		{ VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, fsname, NULL },
	};
	VkVertexInputBindingDescription vb = { 0, 64, VK_VERTEX_INPUT_RATE_VERTEX };
	VkVertexInputAttributeDescription va[32];
	VkPipelineVertexInputStateCreateInfo vi = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
	VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, NULL, 0,
						      VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_FALSE };
	VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, NULL, 0, 1, NULL, 1, NULL };
	VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
	VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, NULL, 0,
						    VK_SAMPLE_COUNT_1_BIT };
	VkPipelineColorBlendAttachmentState cb[8];
	VkPipelineColorBlendStateCreateInfo cbs = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
	VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
	VkPipelineDynamicStateCreateInfo ds = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, NULL, 0, 2, dyn };
	const int ncolor = fs ? (m->fs_out_max + 1 > 0 ? m->fs_out_max + 1 : 1) : 1;
	VkGraphicsPipelineCreateInfo gci = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
	VkPipeline p = VK_NULL_HANDLE;
	VkResult r;

	if (!fs) {
		for (int i = 0; i < m->nvsin; i++)
			va[i] = (VkVertexInputAttributeDescription){ (uint32_t)m->vs_inputs[i], 0, VK_FORMAT_R32G32B32A32_SFLOAT, 0 };
		vi.vertexBindingDescriptionCount = m->nvsin ? 1 : 0;
		vi.pVertexBindingDescriptions = &vb;
		vi.vertexAttributeDescriptionCount = (uint32_t)m->nvsin;
		vi.pVertexAttributeDescriptions = va;
	}
	rs.polygonMode = VK_POLYGON_MODE_FILL;
	rs.cullMode = VK_CULL_MODE_NONE;
	rs.lineWidth = 1.0f;
	rs.rasterizerDiscardEnable = fs ? VK_FALSE : VK_TRUE;     /* a vertex shader alone: nothing is rasterized */
	for (int i = 0; i < 8; i++)
		cb[i] = (VkPipelineColorBlendAttachmentState){ VK_FALSE, 0, 0, 0, 0, 0, 0, 0xF };
	cbs.attachmentCount = (uint32_t)(ncolor > 8 ? 8 : ncolor);
	cbs.pAttachments = cb;
	gci.stageCount = fs ? 2 : 1;
	gci.pStages = st;
	gci.pVertexInputState = &vi;
	gci.pInputAssemblyState = &ia;
	gci.pViewportState = &vp;
	gci.pRasterizationState = &rs;
	gci.pMultisampleState = &ms;
	gci.pColorBlendState = &cbs;
	gci.pDynamicState = &ds;
	gci.layout = pl;
	gci.renderPass = render_pass(ncolor);
	r = vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gci, NULL, &p);
	if (p) vkDestroyPipeline(dev, p, NULL);
	return r;
}

/*
 * The plugin's own capability gate (nvmtl_vk.c nvmtl_spirv_ok): a module that declares a capability the device lacks
 * is refused before vkCreateShaderModule, so the app gets an error and RADV never compiles it. The checker applies
 * the same rule so it measures what the plugin does; AMC_NO_GATE=1 compiles everything (diagnosis only).
 */
static uint32_t gate(const uint32_t *w, size_t n)
{
	if (getenv("AMC_NO_GATE"))
		return 0;
	for (size_t i = 5; i < n; ) {
		uint32_t wc = w[i] >> 16, op = w[i] & 0xFFFF;
		if (wc == 0 || i + wc > n) return 0;
		if (op == 17 && wc == 2) {
			uint32_t cap = w[i + 1];
			int ok = cap == 9 ? f12.shaderFloat16 : cap == 4433 ? f11.storageBuffer16BitAccess :
				 cap == 4434 ? f11.uniformAndStorageBuffer16BitAccess : cap == 5345 ? f12.vulkanMemoryModel :
				 cap == 5346 ? f12.vulkanMemoryModelDeviceScope :
				 cap == 6022 ? (fcm.cooperativeMatrix && f12.shaderFloat16 && f12.vulkanMemoryModel) :
				 cap == 12 ? (f12.shaderBufferInt64Atomics && f12.shaderSharedInt64Atomics) : 1;
			if (!ok) return cap;
		}
		i += wc;
	}
	return 0;
}

static void *slurp(const char *path, size_t *n)
{
	FILE *f = fopen(path, "rb");
	long sz;
	void *b;

	if (!f) return NULL;
	fseek(f, 0, SEEK_END); sz = ftell(f); fseek(f, 0, SEEK_SET);
	if (sz <= 0 || sz % 4) { fclose(f); return NULL; }
	b = malloc((size_t)sz);
	if (fread(b, 1, (size_t)sz, f) != (size_t)sz) { fclose(f); free(b); return NULL; }
	fclose(f);
	*n = (size_t)sz / 4;
	return b;
}

static int compile(const char *list, long start)
{
	FILE *lf = fopen(list, "r");
	char path[4096], why[256];
	long idx = -1;
	VkShaderModule pvs;
	VkShaderModuleCreateInfo pci = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, sizeof(passthrough_vs), passthrough_vs };

	if (!lf) { printf("ERROR cannot open %s\n", list); return 1; }
	if (vkCreateShaderModule(dev, &pci, NULL, &pvs) != VK_SUCCESS) { printf("ERROR pass-through VS\n"); return 1; }
	while (fgets(path, sizeof(path), lf)) {
		struct module m;
		size_t nw = 0;
		uint32_t *w;
		VkShaderModule sm;
		VkShaderModuleCreateInfo smi = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };

		path[strcspn(path, "\r\n")] = 0;
		if (!path[0]) continue;
		if (++idx < start) continue;
		printf("BEGIN %ld %s\n", idx, path);
		fflush(stdout);
		w = slurp(path, &nw);
		if (!w || parse(&m, w, nw) || m.nep == 0) {
			printf("MOD %ld ? FAIL unreadable or not SPIR-V\n", idx);
			fflush(stdout);
			free(w);
			continue;
		}
		{
			uint32_t cap = gate(w, nw);
			if (cap) {
				printf("MOD %ld ? REFUSED capability %u unavailable (the plugin's nvmtl_spirv_ok refuses it too)\n", idx, cap);
				fflush(stdout);
				free(m.ids); free(w);
				continue;
			}
		}
		smi.codeSize = nw * 4;
		smi.pCode = w;
		if (vkCreateShaderModule(dev, &smi, NULL, &sm) != VK_SUCCESS) {
			printf("MOD %ld ? FAIL vkCreateShaderModule\n", idx);
			fflush(stdout);
			free(m.ids); free(w);
			continue;
		}
		for (int e = 0; e < m.nep; e++) {
			const char *stage = m.ep[e].model == 5 ? "compute" : m.ep[e].model == 0 ? "vertex" :
					    m.ep[e].model == 4 ? "fragment" : NULL;
			VkPipelineLayout pl = VK_NULL_HANDLE;
			VkDescriptorSetLayout sl[MAXSET] = { 0 };
			int nsl = 0;
			VkResult r;

			if (!stage) {
				printf("MOD %ld model%u SKIP not a compute, vertex or fragment entry point\n", idx, m.ep[e].model);
				continue;
			}
			reflect(&m, m.ep[e].model);
			why[0] = 0;
			if (m.maxset + 1 > (int)props.limits.maxBoundDescriptorSets) {
				printf("MOD %ld %s FAIL needs %d descriptor sets, device has %u\n", idx, stage, m.maxset + 1,
				       props.limits.maxBoundDescriptorSets);
				continue;
			}
			r = make_layout(&m, &pl, sl, &nsl, why, sizeof(why));
			if (r == VK_SUCCESS) {
				if (m.ep[e].model == 5) {
					VkComputePipelineCreateInfo cpi = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, NULL, 0,
						{ VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_COMPUTE_BIT, sm,
						  m.ep[e].name, NULL }, pl, VK_NULL_HANDLE, 0 };
					VkPipeline p = VK_NULL_HANDLE;
					r = vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &cpi, NULL, &p);
					if (p) vkDestroyPipeline(dev, p, NULL);
				} else if (m.ep[e].model == 0) {
					r = graphics(sm, m.ep[e].name, VK_NULL_HANDLE, NULL, &m, pl);
				} else {
					r = graphics(pvs, "main", sm, m.ep[e].name, &m, pl);
				}
				if (r != VK_SUCCESS) snprintf(why, sizeof(why), "pipeline vk=%d", r);
			}
			printf("MOD %ld %s %s %s\n", idx, stage, r == VK_SUCCESS ? "OK" : "FAIL", why);
			fflush(stdout);
			if (pl) vkDestroyPipelineLayout(dev, pl, NULL);
			for (int s = 0; s < nsl; s++) if (sl[s]) vkDestroyDescriptorSetLayout(dev, sl[s], NULL);
		}
		vkDestroyShaderModule(dev, sm, NULL);
		free(m.ids);
		free(w);
	}
	fclose(lf);
	printf("END %ld\n", idx);
	return 0;
}

int main(int argc, char **argv)
{
	if (argc >= 2 && !strcmp(argv[1], "caps"))
		return setup(0) ? 2 : caps();
	if (argc >= 4 && !strcmp(argv[1], "compile")) {
		if (setup(1)) return 2;
		printf("DEVICE %s\n", props.deviceName);
		return compile(argv[2], atol(argv[3]));
	}
	fprintf(stderr, "usage: amd_metal_check caps | compile <list> <start>\n");
	return 2;
}
