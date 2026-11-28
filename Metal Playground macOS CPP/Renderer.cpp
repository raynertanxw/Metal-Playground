//
//  Renderer.cpp
//  Metal Playground macOS CPP
//
//  Created by Rayner Tan on 21/8/25.
//

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstring>
#include <fstream>
#include <sstream>
#include "Renderer.hpp"
#include "ShaderTypes.h"
#include "RendererTester.hpp"

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#include "json.hpp"
using json = nlohmann::json;

// MARK: - JSON Mapping
void from_json(const json& j, Bounds& b) {
    j.at("left").get_to(b.left);
    j.at("bottom").get_to(b.bottom);
    j.at("right").get_to(b.right);
    j.at("top").get_to(b.top);
}

void from_json(const json& j, Glyph& g) {
    j.at("unicode").get_to(g.unicode);
    j.at("advance").get_to(g.advance);

    if (j.contains("planeBounds") && !j["planeBounds"].is_null()) {
        g.planeBounds = j["planeBounds"].get<Bounds>();
    } else {
        g.planeBounds = std::nullopt;
    }

    if (j.contains("atlasBounds") && !j["atlasBounds"].is_null()) {
        g.atlasBounds = j["atlasBounds"].get<Bounds>();
    } else {
        g.atlasBounds = std::nullopt;
    }
}

void from_json(const json& j, Kerning& k) {
    j.at("unicode1").get_to(k.unicode1);
    j.at("unicode2").get_to(k.unicode2);
    j.at("advance").get_to(k.advance);
}

void from_json(const json& j, AtlasMetrics& a) {
    j.at("type").get_to(a.type);
    j.at("distanceRange").get_to(a.distanceRange);
    j.at("size").get_to(a.size);
    j.at("width").get_to(a.width);
    j.at("height").get_to(a.height);
    j.at("yOrigin").get_to(a.yOrigin);
}

void from_json(const json& j, FontMetrics& m) {
    j.at("emSize").get_to(m.emSize);
    j.at("lineHeight").get_to(m.lineHeight);
    j.at("ascender").get_to(m.ascender);
    j.at("descender").get_to(m.descender);
    j.at("underlineY").get_to(m.underlineY);
    j.at("underlineThickness").get_to(m.underlineThickness);
}

void from_json(const json& j, FontAtlas& f) {
    j.at("atlas").get_to(f.atlas);
    j.at("metrics").get_to(f.metrics);
    j.at("glyphs").get_to(f.glyphs);
    j.at("kerning").get_to(f.kerning);
}

// MARK: - Math & UTF-8 Helpers
static inline simd_float4x4 makeTranslate(float tx, float ty)
{
    simd_float4x4 m = matrix_identity_float4x4;
    m.columns[3].x = tx;
    m.columns[3].y = ty;
    return m;
}

static inline simd_float4x4 makeScale(float sx, float sy)
{
    simd_float4x4 m = matrix_identity_float4x4;
    m.columns[0].x = sx;
    m.columns[1].y = sy;
    m.columns[2].z = 1.0f;
    return m;
}

static inline simd_float4x4 makeRotationZ(float angle)
{
    simd_float4x4 m = matrix_identity_float4x4;
    float c = std::cos(angle);
    float s = std::sin(angle);

    m.columns[0].x =  c;
    m.columns[0].y =  s;
    m.columns[1].x = -s;
    m.columns[1].y =  c;
    return m;
}

// NOTE: Use this if possible, most efficient!
static inline simd_float4x4 makeCombi(float tx, float ty, float scaleX, float scaleY, float rotationZ)
{
    simd_float4x4 m = matrix_identity_float4x4;
    float c = std::cos(rotationZ);
    float s = std::sin(rotationZ);

    m.columns[0] = simd_float4{c * scaleX, s * scaleX, 0.0f, 0.0f};
    m.columns[1] = simd_float4{-s * scaleY, c * scaleY, 0.0f, 0.0f};
    m.columns[3] = simd_float4{tx, ty, 0.0f, 1.0f};

    return m;
}

static inline simd_float4x4 pixelSpaceProjection(float screenWidth, float screenHeight)
{
    float scaleX = 2.0f / screenWidth;
    float scaleY = 2.0f / screenHeight;

    return simd_float4x4{
        simd_float4{ scaleX, 0.0f,   0.0f, 0.0f },
        simd_float4{ 0.0f,   scaleY, 0.0f, 0.0f },
        simd_float4{ 0.0f,   0.0f,   1.0f, 0.0f },
        simd_float4{ 0.0f,   0.0f,   0.0f, 1.0f }
    };
}

static inline uint32_t decodeNextUTF8(const char*& p)
{
    const uint8_t b0 = static_cast<uint8_t>(*p++);
    if (b0 < 0x80) {
        return b0;
    }
    if ((b0 & 0xE0) == 0xC0 && p[0] != '\0') {
        const uint8_t b1 = static_cast<uint8_t>(*p++);
        return ((b0 & 0x1F) << 6) | (b1 & 0x3F);
    }
    if ((b0 & 0xF0) == 0xE0 && p[0] != '\0' && p[1] != '\0') {
        const uint8_t b1 = static_cast<uint8_t>(*p++);
        const uint8_t b2 = static_cast<uint8_t>(*p++);
        return ((b0 & 0x0F) << 12) | ((b1 & 0x3F) << 6) | (b2 & 0x3F);
    }
    if ((b0 & 0xF8) == 0xF0 && p[0] != '\0' && p[1] != '\0' && p[2] != '\0') {
        const uint8_t b1 = static_cast<uint8_t>(*p++);
        const uint8_t b2 = static_cast<uint8_t>(*p++);
        const uint8_t b3 = static_cast<uint8_t>(*p++);
        return ((b0 & 0x07) << 18) | ((b1 & 0x3F) << 12) | ((b2 & 0x3F) << 6) | (b3 & 0x3F);
    }
    return b0;
}

// MARK: - Lifecycle
Renderer::Renderer( MTL::Device* pDevice, MTK::View* pView )
{
    assert(sizeof(EntityInstanceData) == 128);
    assert(sizeof(GlyphInstanceData) == 64);

    inFlightSemaphore = dispatch_semaphore_create(Renderer::maxBuffersInFlight);

    drawBatchesArr = new DrawBatch[drawBatchMaxCount];
    for (int i = 0; i < drawbatchtype_count; ++i) nextStartIndexForTypePtr[i] = 0;
    for (int i = 0; i < drawbatchtype_count; ++i) strideSizesPtr[i] = 0;

    strideSizesPtr[drawbatchtype_entity] = sizeof(EntityInstanceData);
    strideSizesPtr[drawbatchtype_text] = sizeof(GlyphInstanceData);

    device = pDevice->retain();
    commandQueue = device->newCommandQueue();

    buildEntityBuffers();
    buildTextBuffers();

    buildEntityPipeline(pView->colorPixelFormat());
    buildTextPipeline(pView->colorPixelFormat());

    loadAtlasTextureAndUV("main_atlas");
    loadTextInfoAndTexture();

    CGSize initialSize = pView->drawableSize();
    if (initialSize.width > 0.0 && initialSize.height > 0.0) {
        drawableSizeWillChange(pView, initialSize);
    }
}

Renderer::~Renderer()
{
    delete[] drawBatchesArr;
    drawBatchesArr = nullptr;

    entityVertexBuffer->release();
    entityTriInstanceBuffer->release();
    atlasSamplerState->release();
    entityPipelineState->release();

    textTriInstanceBuffer->release();
    textSamplerState->release();
    textPipelineState->release();

    mainAtlasTexture->release();
    fontTexture->release();

    commandQueue->release();
    device->release();
}

void Renderer::buildEntityBuffers()
{
    using namespace NS;
    int verticeCount = sizeof(entityBaseSquareVertices) / sizeof(entityBaseSquareVertices[0]);
    assert(verticeCount == 4);
    entityVertexBuffer = device->newBuffer(&entityBaseSquareVertices, verticeCount * sizeof(EntityVertex), MTL::ResourceStorageModeShared);
    entityVertexBuffer->setLabel(String::string("Entity Square Vertex Buffer", StringEncoding::UTF8StringEncoding));

    const int entityTriInstanceBufferSize = sizeof(EntityInstanceData) * entityMaxInstanceCount * maxBuffersInFlight;
    entityTriInstanceBuffer = device->newBuffer(entityTriInstanceBufferSize, MTL::ResourceStorageModeShared);
    entityTriInstanceBuffer->setLabel(String::string("Entity Tri Instance Buffer", StringEncoding::UTF8StringEncoding));
    entityInstancesPtr = static_cast<EntityInstanceData*>(entityTriInstanceBuffer->contents());
}

void Renderer::buildTextBuffers()
{
    using namespace NS;
    const int textTriInstanceBufferSize = sizeof(GlyphInstanceData) * textMaxGlyphCount * maxBuffersInFlight;
    textTriInstanceBuffer = device->newBuffer(textTriInstanceBufferSize, MTL::ResourceStorageModeShared);
    textTriInstanceBuffer->setLabel(String::string("Text Tri Instance Buffer", StringEncoding::UTF8StringEncoding));
    textGlyphInstancesPtr = static_cast<GlyphInstanceData*>(textTriInstanceBuffer->contents());
}

void Renderer::updateTriBufferStates()
{
    triBufferIndex = (triBufferIndex + 1) % maxBuffersInFlight;

    entityTriInstanceBufferOffset = sizeof(EntityInstanceData) * entityMaxInstanceCount * triBufferIndex;
    entityInstancesPtr = static_cast<EntityInstanceData*>(entityTriInstanceBuffer->contents()) + (entityMaxInstanceCount * triBufferIndex);

    textTriInstanceBufferOffset = sizeof(GlyphInstanceData) * textMaxGlyphCount * triBufferIndex;
    textGlyphInstancesPtr = static_cast<GlyphInstanceData*>(textTriInstanceBuffer->contents()) + (textMaxGlyphCount * triBufferIndex);
}

void Renderer::buildEntityPipeline(MTL::PixelFormat pixelFormat)
{
    using namespace NS;
    using NS::StringEncoding::UTF8StringEncoding;
    MTL::Library* library = device->newDefaultLibrary();

    MTL::Function* vertFunc = library->newFunction(String::string("vertex_entity", UTF8StringEncoding));
    MTL::Function* fragFunc = library->newFunction(String::string("fragment_entity", UTF8StringEncoding));

    MTL::RenderPipelineDescriptor* pipelineDesc = MTL::RenderPipelineDescriptor::alloc()->init();
    pipelineDesc->setVertexFunction(vertFunc);
    pipelineDesc->setFragmentFunction(fragFunc);

    MTL::RenderPipelineColorAttachmentDescriptor* colorAttachment = pipelineDesc->colorAttachments()->object(0);
    colorAttachment->setPixelFormat(pixelFormat);
    colorAttachment->setBlendingEnabled(true);
    colorAttachment->setRgbBlendOperation(MTL::BlendOperationAdd);
    colorAttachment->setAlphaBlendOperation(MTL::BlendOperationAdd);
    colorAttachment->setSourceRGBBlendFactor(MTL::BlendFactorSourceAlpha);
    colorAttachment->setDestinationRGBBlendFactor(MTL::BlendFactorOneMinusSourceAlpha);
    colorAttachment->setSourceAlphaBlendFactor(MTL::BlendFactorSourceAlpha);
    colorAttachment->setDestinationAlphaBlendFactor(MTL::BlendFactorOneMinusSourceAlpha);

    NS::Error* err = nullptr;
    entityPipelineState = device->newRenderPipelineState(pipelineDesc, &err);
    if (!entityPipelineState) {
        __builtin_printf("%s", err->localizedDescription()->utf8String());
        assert(false);
    }

    MTL::SamplerDescriptor* sampleDesc = MTL::SamplerDescriptor::alloc()->init();
    sampleDesc->setMinFilter(MTL::SamplerMinMagFilterLinear);
    sampleDesc->setMagFilter(MTL::SamplerMinMagFilterNearest); // NOTE: linear can cause some bleeding from neighbouring edges in atlas.
    sampleDesc->setMipFilter(MTL::SamplerMipFilterLinear);
    atlasSamplerState = device->newSamplerState(sampleDesc);
    assert(atlasSamplerState);

    sampleDesc->release();
    pipelineDesc->release();
    library->release();
    fragFunc->release();
    vertFunc->release();
}

void Renderer::buildTextPipeline(MTL::PixelFormat pixelFormat)
{
    using namespace NS;
    using NS::StringEncoding::UTF8StringEncoding;
    MTL::Library* library = device->newDefaultLibrary();

    MTL::Function* vertFunc = library->newFunction(String::string("vertex_text", UTF8StringEncoding));
    MTL::Function* fragFunc = library->newFunction(String::string("fragment_text", UTF8StringEncoding));

    MTL::RenderPipelineDescriptor* pipelineDesc = MTL::RenderPipelineDescriptor::alloc()->init();
    pipelineDesc->setVertexFunction(vertFunc);
    pipelineDesc->setFragmentFunction(fragFunc);

    MTL::RenderPipelineColorAttachmentDescriptor* colorAttachment = pipelineDesc->colorAttachments()->object(0);
    colorAttachment->setPixelFormat(pixelFormat);
    colorAttachment->setBlendingEnabled(true);
    colorAttachment->setRgbBlendOperation(MTL::BlendOperationAdd);
    colorAttachment->setAlphaBlendOperation(MTL::BlendOperationAdd);
    colorAttachment->setSourceRGBBlendFactor(MTL::BlendFactorSourceAlpha);
    colorAttachment->setDestinationRGBBlendFactor(MTL::BlendFactorOneMinusSourceAlpha);
    colorAttachment->setSourceAlphaBlendFactor(MTL::BlendFactorSourceAlpha);
    colorAttachment->setDestinationAlphaBlendFactor(MTL::BlendFactorOneMinusSourceAlpha);

    NS::Error* err = nullptr;
    textPipelineState = device->newRenderPipelineState(pipelineDesc, &err);
    if (!textPipelineState) {
        __builtin_printf("%s", err->localizedDescription()->utf8String());
        assert(false);
    }

    MTL::SamplerDescriptor* sampleDesc = MTL::SamplerDescriptor::alloc()->init();
    sampleDesc->setMinFilter(MTL::SamplerMinMagFilterLinear);
    sampleDesc->setMagFilter(MTL::SamplerMinMagFilterLinear);
    sampleDesc->setMipFilter(MTL::SamplerMipFilterLinear);
    textSamplerState = device->newSamplerState(sampleDesc);
    assert(textSamplerState);

    sampleDesc->release();
    pipelineDesc->release();
    library->release();
    fragFunc->release();
    vertFunc->release();
}

static std::string formatResourceURL(const std::string& filename, const std::string& extension)
{
    using namespace std;
    string result;

    CFStringRef cf_filename = CFStringCreateWithCString(kCFAllocatorDefault, filename.c_str(), kCFStringEncodingUTF8);
    CFStringRef cf_ext = CFStringCreateWithCString(kCFAllocatorDefault, extension.c_str(), kCFStringEncodingUTF8);
    CFURLRef cf_rscUrl = CFBundleCopyResourceURL(CFBundleGetMainBundle(), cf_filename, cf_ext, nullptr);
    assert(cf_rscUrl);

    CFStringRef path = CFURLCopyFileSystemPath(cf_rscUrl, kCFURLPOSIXPathStyle);
    assert(path);

    const char* cPath = CFStringGetCStringPtr(path, kCFStringEncodingUTF8);
    if (cPath) {
        result = string(cPath);
    } else {
        CFIndex length = CFStringGetLength(path);
        CFIndex maxSize = CFStringGetMaximumSizeForEncoding(length, kCFStringEncodingUTF8) + 1;
        char* buffer = new char[maxSize];
        if (CFStringGetCString(path, buffer, maxSize, kCFStringEncodingUTF8)) {
            result = string(buffer);
        }
        delete[] buffer;
    }

    CFRelease(path);
    CFRelease(cf_rscUrl);
    CFRelease(cf_ext);
    CFRelease(cf_filename);

    return result;
}

static MTL::Texture* loadTexture(int width, int height, const std::string& imageUrl, MTL::Device* device, bool hasAlpha)
{
    MTL::TextureDescriptor* textureDesc = MTL::TextureDescriptor::alloc()->init();
    textureDesc->setWidth(width);
    textureDesc->setHeight(height);
    textureDesc->setPixelFormat(MTL::PixelFormatRGBA8Unorm);
    textureDesc->setTextureType(MTL::TextureType2D);
    textureDesc->setStorageMode(MTL::StorageModeShared);
    textureDesc->setUsage(MTL::ResourceUsageSample | MTL::ResourceUsageRead);

    MTL::Texture* resultTexture = device->newTexture(textureDesc);
    int numChannels = hasAlpha ? 4 : 3;
    unsigned char* imageData = stbi_load(imageUrl.c_str(), &width, &height, &numChannels, 4); // NOTE: Force to always return 4 channels
    if (imageData) {
        resultTexture->replaceRegion(MTL::Region(0, 0, 0, width, height, 1), 0, reinterpret_cast<uint8_t*>(imageData), width * 4);
        stbi_image_free(imageData);
    }
    textureDesc->release();
    return resultTexture;
}

void Renderer::loadAtlasTextureAndUV(const std::string& filename)
{
    using namespace std;

    string imageFileUrl = formatResourceURL(filename, "png");
    string uvFileUrl = formatResourceURL(filename, "txt");

    ifstream file(uvFileUrl);
    assert(file.is_open());
    string line;

    // 1. Read the first line (count and texture size)
    getline(file, line);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    std::istringstream headerIss(line);
    int spriteCount = 0;
    float textureSize = 0.0f;

    if (!(headerIss >> spriteCount >> textureSize)) {
        textureSize = 0.0f;
    }
    assert(textureSize > 0.0f);

    // 2. Load the Texture data using the parsed textureSize
    mainAtlasTexture = loadTexture(static_cast<int>(textureSize), static_cast<int>(textureSize), imageFileUrl, device, true);

    // 3. Load the UV data (lines already advanced past the first one)
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;

        std::istringstream iss(line);
        std::string name;
        float x, y, w, h;

        if (iss >> name >> x >> y >> w >> h) {
            simd::float2 minUV = {x / textureSize, y / textureSize};
            simd::float2 maxUV = {(x + w) / textureSize, (y + h) / textureSize};

            mainAtlasUVRects[name] = {minUV, maxUV};
        }
    }
    assert(static_cast<int>(mainAtlasUVRects.size()) == spriteCount);
    file.close();
}

void Renderer::loadTextInfoAndTexture()
{
    using namespace std;

    string fontName = "roboto";
    string fontImageUrl = formatResourceURL(fontName, "png");
    string fontJsonUrl = formatResourceURL(fontName, "json");

    // Load JSON file first so atlas dimensions are read directly from metadata
    ifstream file(fontJsonUrl);
    assert(file.is_open());

    json j;
    file >> j;
    fontAtlas = j.get<FontAtlas>();
    file.close();

    for (const auto& glyph : fontAtlas.glyphs) {
        fontGlyphs[static_cast<uint32_t>(glyph.unicode)] = glyph;
    }

    for (const auto& kern : fontAtlas.kerning) {
        uint64_t key = (static_cast<uint64_t>(kern.unicode1) << 32) | static_cast<uint64_t>(kern.unicode2);
        fontKerning[key] = kern;
    }

    // Load the Texture data
    fontTexture = loadTexture(fontAtlas.atlas.width, fontAtlas.atlas.height, fontImageUrl, device, false);
}

CGSize Renderer::readScreenSize() { return screenSize; }
float Renderer::readTime() { return time; }

// MARK: - Draw Function
void Renderer::draw( MTK::View* pView )
{
    NS::AutoreleasePool* pPool = NS::AutoreleasePool::alloc()->init();

    dispatch_semaphore_wait(inFlightSemaphore, DISPATCH_TIME_FOREVER);
    MTL::CommandBuffer* cmdBuffer = commandQueue->commandBuffer();
    if (cmdBuffer) {
        cmdBuffer->addCompletedHandler(^void(MTL::CommandBuffer* completedBuffer) {
            dispatch_semaphore_signal(inFlightSemaphore);
        });

        updateTriBufferStates();
        drawBatchCount = 0;
        for (int iBatchType = 0; iBatchType < drawbatchtype_count; ++iBatchType) {
            nextStartIndexForTypePtr[iBatchType] = 0;
        }
        curDrawBatchType = drawbatchtype_none;
        entityInstanceCount = 0;
        textGlyphCount = 0;

        const CFTimeInterval now = CACurrentMediaTime();
        if (lastFrameTimestamp > 0.0) {
            const double dt = std::min(now - lastFrameTimestamp, 0.1);
            time += static_cast<float>(dt);
        }
        lastFrameTimestamp = now;

        testUpdateGameState(this);

        MTL::RenderPassDescriptor* renderPassDesc = pView->currentRenderPassDescriptor();
        MTL::RenderCommandEncoder* encoder = renderPassDesc ? cmdBuffer->renderCommandEncoder(renderPassDesc) : nullptr;
        if (renderPassDesc && encoder) {
            encoder->setLabel(NS::String::string("Primary Render Encoder", NS::StringEncoding::UTF8StringEncoding));

            // NON-COLLIDING UNIFORMS OUTSIDE THE LOOP to avoid redundant command encodings
            // Entity uses Vertex Buffer Index 2. Text never touches Index 2.
            encoder->setVertexBytes(&entityUniforms, sizeof(entityUniforms), BufferIndexUniforms);

            // Text uses Fragment Buffer Index 0. Entity uses no fragment buffers.
            TextFragmentUniforms textUniforms = TextFragmentUniforms{
                .distanceRange = static_cast<float>(fontAtlas.atlas.distanceRange)
            };
            encoder->setFragmentBytes(&textUniforms, sizeof(TextFragmentUniforms), 0);

            for (int iBatch = 0; iBatch < drawBatchCount; ++iBatch) {
                const DrawBatch batch = drawBatchesArr[iBatch];
                assert(batch.count > 0);
                assert(batch.startIndex >= 0);
                switch (batch.type) {
                    case drawbatchtype_count: {
                        __builtin_printf("Draw Batch with type count, should never be implemented\n");
                        assert(false);
                    } break;
                    case drawbatchtype_none: {
                        __builtin_printf("Draw Batch with type none\n");
                        assert(false);
                    } break;
                    case drawbatchtype_entity: {
                        encoder->setRenderPipelineState(entityPipelineState);
                        encoder->setVertexBuffer(entityVertexBuffer, 0, BufferIndexVertices);

                        encoder->setVertexBuffer(entityTriInstanceBuffer,
                                                 entityTriInstanceBufferOffset + (sizeof(EntityInstanceData) * batch.startIndex),
                                                 BufferIndexInstances);

                        encoder->setFragmentTexture(mainAtlasTexture, 0);
                        encoder->setFragmentSamplerState(atlasSamplerState, 0);
                        encoder->drawPrimitives(MTL::PrimitiveTypeTriangleStrip,
                                                static_cast<NS::UInteger>(0),
                                                static_cast<NS::UInteger>(4),
                                                static_cast<NS::UInteger>(batch.count));
                    } break;
                    case drawbatchtype_text: {
                        encoder->setRenderPipelineState(textPipelineState);
                        encoder->setVertexBuffer(textTriInstanceBuffer,
                                                 textTriInstanceBufferOffset + (sizeof(GlyphInstanceData) * batch.startIndex),
                                                 TextBufferIndexVertices);

                        simd_float4x4 bindableProjMatrix = projectionMatrix;
                        encoder->setVertexBytes(&bindableProjMatrix, sizeof(simd_float4x4), TextBufferIndexProjectionMatrix);

                        encoder->setFragmentTexture(fontTexture, 0);
                        encoder->setFragmentSamplerState(textSamplerState, 0);

                        encoder->drawPrimitives(MTL::PrimitiveTypeTriangleStrip,
                                                static_cast<NS::UInteger>(0),
                                                static_cast<NS::UInteger>(4),
                                                static_cast<NS::UInteger>(batch.count));
                    } break;
                }
            }

            encoder->endEncoding();
            if (pView->currentDrawable()) {
                cmdBuffer->presentDrawable(pView->currentDrawable());

                // NOTE: For debugging
                const CFTimeInterval frameNow = CACurrentMediaTime();
                if (lastRenderTimestamp == 0.0) {
                    lastRenderTimestamp = frameNow;
                }
                renderFrameCount += 1;
                const double delta = frameNow - lastRenderTimestamp;
                if (delta >= 1.0) {
                    reportedFPS = static_cast<double>(renderFrameCount) / delta;
                    lastRenderTimestamp = frameNow;
                    renderFrameCount = 0;
                    if (onFramePresented) {
                        onFramePresented(reportedFPS);
                    }
                }
            }
        }

        cmdBuffer->commit();
    }

    pPool->release();
}

void Renderer::drawableSizeWillChange( MTK::View* pView, CGSize size )
{
    __builtin_printf("drawableSizeWillChange called, (%0.f, %0.f)\n", size.width, size.height);
    screenSize = size;
    projectionMatrix = pixelSpaceProjection(static_cast<float>(size.width), static_cast<float>(size.height));
    entityUniforms = EntityUniforms{projectionMatrix};
}

inline int Renderer::addToDrawBatchAndGetAdjustedIndex(DrawBatchType type, int increment)
{
    int nextStartIndex = nextStartIndexForTypePtr[type];
    const int batchIndex = drawBatchCount;
    const DrawBatchType curType = curDrawBatchType;

    // Fast path: return early
    if (curType == type) {
        const int newEndIndex = nextStartIndex + increment;
        assert(type == drawbatchtype_entity ? newEndIndex <= entityMaxInstanceCount : newEndIndex <= textMaxGlyphCount);
        drawBatchesArr[batchIndex - 1].count += increment;
        nextStartIndexForTypePtr[type] = newEndIndex;
        return nextStartIndex;
    }

    // Infrequent path: Switching types (256-byte offset alignment requirement)
    const int alignmentSize = 256;
    const int alignmentCount = alignmentSize / strideSizesPtr[type];
    const int misalignment = nextStartIndex % alignmentCount;

    if (misalignment != 0) {
        nextStartIndex += alignmentCount - misalignment;
    }

    const int newEndIndex = nextStartIndex + increment;
    assert(drawBatchCount < drawBatchMaxCount);
    assert(type == drawbatchtype_entity ? newEndIndex <= entityMaxInstanceCount : newEndIndex <= textMaxGlyphCount);

    curDrawBatchType = type;
    drawBatchesArr[batchIndex] = DrawBatch{
        .type = type,
        .startIndex = nextStartIndex,
        .count = increment
    };
    drawBatchCount += 1;

    nextStartIndexForTypePtr[type] = newEndIndex;
    return nextStartIndex;
}

// MARK: - ATLAS DRAWING FUNCTIONS
void Renderer::drawSprite(const char* spriteName, float x, float y, float width, float height, uint8_t r, uint8_t g, uint8_t b, uint8_t a, float rotationRadians)
{
    drawSprite(spriteName, x, y, width, height, colorFromBytes(r, g, b, a), rotationRadians);
}

void Renderer::drawSprite(const char* spriteName, float x, float y, float width, float height, simd_float4 color, float rotationRadians)
{
    auto it = mainAtlasUVRects.find(spriteName);
    if (it == mainAtlasUVRects.end()) {
        __builtin_printf("Missing sprite: %s\n", spriteName);
        assert(false);
        return;
    }

    const int index = addToDrawBatchAndGetAdjustedIndex(drawbatchtype_entity, 1);
    const AtlasUVRect& uvRect = it->second;
    entityInstancesPtr[index] = EntityInstanceData{
        .transform = makeCombi(x, y, width, height, rotationRadians),
        .color = color,
        .atlasUVs = simd_float4{uvRect.minUV.x, uvRect.minUV.y, uvRect.maxUV.x, uvRect.maxUV.y},
        .sdfParams = simd_float4{0.0f, 0.0f, 0.0f, 0.0f},
        .shapeType = ShapeTypeAtlas,
        .__padding = {0, 0, 0}
    };
    ++entityInstanceCount;
}

// MARK: - UNIVERSAL MORPH DRAWING (Core Functions)
void Renderer::drawMorph(float x, float y, float width, float height, float cornerRadius, simd_float4 color, float rotationRadians)
{
    const int index = addToDrawBatchAndGetAdjustedIndex(drawbatchtype_entity, 1);
    entityInstancesPtr[index] = EntityInstanceData{
        .transform = makeCombi(x, y, width, height, rotationRadians),
        .color = color,
        .atlasUVs = simd_float4{0.0f, 0.0f, 0.0f, 0.0f},
        .sdfParams = simd_float4{width / 2.0f, height / 2.0f, cornerRadius, 0.0f},
        .shapeType = ShapeTypeRoundBoxSDF,
        .__padding = {0, 0, 0}
    };
    ++entityInstanceCount;
}

void Renderer::drawMorphLines(float x, float y, float width, float height, float cornerRadius, float thickness, simd_float4 color, float rotationRadians)
{
    const int index = addToDrawBatchAndGetAdjustedIndex(drawbatchtype_entity, 1);
    entityInstancesPtr[index] = EntityInstanceData{
        .transform = makeCombi(x, y, width, height, rotationRadians),
        .color = color,
        .atlasUVs = simd_float4{0.0f, 0.0f, 0.0f, 0.0f},
        .sdfParams = simd_float4{width / 2.0f, height / 2.0f, cornerRadius, thickness},
        .shapeType = ShapeTypeRoundBoxSDFLines,
        .__padding = {0, 0, 0}
    };
    ++entityInstanceCount;
}

// MARK: - LEGACY PRIMITIVE WRAPPERS (Fully Backwards Compatible)
void Renderer::drawEntityCircle(float x, float y, float radius, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    drawMorph(x, y, radius * 2.0f, radius * 2.0f, radius, colorFromBytes(r, g, b, a));
}
void Renderer::drawEntityCircle(float x, float y, float radius, simd_float4 color) {
    drawMorph(x, y, radius * 2.0f, radius * 2.0f, radius, color);
}

void Renderer::drawEntityCircleLines(float x, float y, float radius, float thickness, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    drawMorphLines(x, y, radius * 2.0f, radius * 2.0f, radius, thickness, colorFromBytes(r, g, b, a));
}
void Renderer::drawEntityCircleLines(float x, float y, float radius, float thickness, simd_float4 color) {
    drawMorphLines(x, y, radius * 2.0f, radius * 2.0f, radius, thickness, color);
}

void Renderer::drawEntityLine(float x1, float y1, float x2, float y2, float thickness, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    drawEntityLine(x1, y1, x2, y2, thickness, colorFromBytes(r, g, b, a));
}
void Renderer::drawEntityLine(float x1, float y1, float x2, float y2, float thickness, simd_float4 color) {
    const float dx = x2 - x1;
    const float dy = y2 - y1;
    const float length = std::sqrt(dx * dx + dy * dy);
    const float angle = std::atan2(dy, dx);
    const float cx = (x1 + x2) * 0.5f;
    const float cy = (y1 + y2) * 0.5f;

    drawMorph(cx, cy, length, thickness, 0.0f, color, angle);
}

void Renderer::drawEntityRect(float x, float y, float width, float height, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    drawMorph(x + (width / 2.0f), y + (height / 2.0f), width, height, 0.0f, colorFromBytes(r, g, b, a));
}
void Renderer::drawEntityRect(float x, float y, float width, float height, simd_float4 color) {
    drawMorph(x + (width / 2.0f), y + (height / 2.0f), width, height, 0.0f, color);
}

void Renderer::drawEntityRoundedRect(float x, float y, float width, float height, float cornerRadius, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    drawMorph(x + (width / 2.0f), y + (height / 2.0f), width, height, cornerRadius, colorFromBytes(r, g, b, a));
}
void Renderer::drawEntityRoundedRect(float x, float y, float width, float height, float cornerRadius, simd_float4 color) {
    drawMorph(x + (width / 2.0f), y + (height / 2.0f), width, height, cornerRadius, color);
}

void Renderer::drawEntityRectLines(float x, float y, float width, float height, float thickness, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    drawMorphLines(x + (width / 2.0f), y + (height / 2.0f), width, height, 0.0f, thickness, colorFromBytes(r, g, b, a));
}
void Renderer::drawEntityRectLines(float x, float y, float width, float height, float thickness, simd_float4 color) {
    drawMorphLines(x + (width / 2.0f), y + (height / 2.0f), width, height, 0.0f, thickness, color);
}

// MARK: - TEXT MESH BUILDING (Explicit Caller-Owned Cache)
TextMesh Renderer::makeTextMesh(const char* text)
{
    TextMesh mesh;
    if (text) {
        mesh.text = text;
        mesh.unscaledSize = buildLocalGlyphs(text, mesh.glyphs);
    }
    return mesh;
}

void Renderer::updateTextMesh(TextMesh& mesh, const char* text)
{
    const char* safeText = text ? text : "";
    if (mesh.text == safeText) return;
    mesh.text = safeText;
    mesh.unscaledSize = buildLocalGlyphs(safeText, mesh.glyphs);
}

// MARK: - TEXT DRAWING (Cached Instanced SIMD Path)
void Renderer::drawText(const TextMesh& mesh,
                        float posX, float posY,
                        float fontSize,
                        simd::float4 color)
{
    if (mesh.isEmpty()) return;

    const int count = static_cast<int>(mesh.glyphs.size());
    const int startIndex = addToDrawBatchAndGetAdjustedIndex(drawbatchtype_text, count);
    const simd_float4 origin = simd_float4{posX, posY, posX, posY};
    GlyphInstanceData* dst = textGlyphInstancesPtr + startIndex;
    const LocalGlyph* src = mesh.glyphs.data();

    for (int i = 0; i < count; ++i) {
        const LocalGlyph& g = src[i];
        dst[i] = GlyphInstanceData{
            .posRect = origin + g.posRect * fontSize,
            .uvRect = g.uvRect,
            .textColor = color,
            .__padding = {0, 0, 0, 0}
        };
    }
    textGlyphCount += count;
}

// MARK: - TEXT DRAWING (Zero-Allocation Direct Instanced Path)
void Renderer::drawText(const char* text,
                        float posX, float posY,
                        float fontSize,
                        simd::float4 color)
{
    if (!text || text[0] == '\0') return;

    const int maxGlyphs = static_cast<int>(std::strlen(text));
    const DrawBatchType prevBatchType = curDrawBatchType;
    const int startIndex = addToDrawBatchAndGetAdjustedIndex(drawbatchtype_text, maxGlyphs);
    GlyphInstanceData* dst = textGlyphInstancesPtr + startIndex;

    const int actualCount = writeDirectGlyphs(
        text,
        posX,
        posY,
        fontSize,
        color,
        dst
    );

    // Reclaim unused buffer slots if whitespace/control characters were skipped
    if (actualCount < maxGlyphs) {
        const int unused = maxGlyphs - actualCount;
        nextStartIndexForTypePtr[drawbatchtype_text] -= unused;

        if (actualCount == 0 && prevBatchType != drawbatchtype_text) {
            drawBatchCount -= 1;
            curDrawBatchType = drawBatchCount > 0 ? drawBatchesArr[drawBatchCount - 1].type : drawbatchtype_none;
        } else {
            drawBatchesArr[drawBatchCount - 1].count -= unused;
        }
    }

    textGlyphCount += actualCount;
}

simd_float2 Renderer::buildLocalGlyphs(const char* text, std::vector<LocalGlyph>& glyphs)
{
    glyphs.clear(); // keeps allocated capacity
    if (!text || text[0] == '\0') return simd_float2{0.0f, 0.0f};
    glyphs.reserve(std::strlen(text));

    const float atlasWidth  = static_cast<float>(fontAtlas.atlas.width);
    const float atlasHeight = static_cast<float>(fontAtlas.atlas.height);
    const float invEmSize   = 1.0f / static_cast<float>(fontAtlas.metrics.emSize);

    const float lineHeight  = static_cast<float>(fontAtlas.metrics.lineHeight) * invEmSize;
    const float ascender    = static_cast<float>(fontAtlas.metrics.ascender) * invEmSize;

    float cursorX = 0.0f;
    float cursorY = -ascender;
    float maxXInLine = 0.0f;
    float maxLineWidth = 0.0f;
    int lineCount = 1;
    uint32_t previousChar = 0;

    const char* p = text;
    while (*p != '\0') {
        const uint32_t unicode = decodeNextUTF8(p);
        if (unicode == '\n') {
            maxLineWidth = std::max(maxLineWidth, maxXInLine);
            cursorX = 0.0f;
            maxXInLine = 0.0f;
            cursorY -= lineHeight;
            lineCount += 1;
            previousChar = 0;
            continue;
        }

        if (previousChar != 0) {
            const uint64_t key = (static_cast<uint64_t>(previousChar) << 32) | static_cast<uint64_t>(unicode);
            auto kIt = fontKerning.find(key);
            if (kIt != fontKerning.end()) {
                cursorX += static_cast<float>(kIt->second.advance) * invEmSize;
            }
        }

        auto gIt = fontGlyphs.find(unicode);
        if (gIt == fontGlyphs.end()) {
            previousChar = 0;
            continue;
        }
        const Glyph& glyph = gIt->second;

        if (glyph.planeBounds && glyph.atlasBounds) {
            const Bounds& plane = *glyph.planeBounds;
            const Bounds& atlas = *glyph.atlasBounds;

            const float x0 = cursorX + static_cast<float>(plane.left) * invEmSize;
            const float y0 = cursorY + static_cast<float>(plane.bottom) * invEmSize;
            const float x1 = cursorX + static_cast<float>(plane.right) * invEmSize;
            const float y1 = cursorY + static_cast<float>(plane.top) * invEmSize;

            maxXInLine = std::max(maxXInLine, x1);

            const float u0 = static_cast<float>(atlas.left) / atlasWidth;
            const float u1 = static_cast<float>(atlas.right) / atlasWidth;
            const float v0 = (atlasHeight - static_cast<float>(atlas.top)) / atlasHeight;
            const float v1 = (atlasHeight - static_cast<float>(atlas.bottom)) / atlasHeight;

            glyphs.push_back(LocalGlyph{
                .posRect = simd_float4{x0, y0, x1, y1},
                .uvRect = simd_float4{u0, v0, u1, v1}
            });
        } else {
            maxXInLine = std::max(maxXInLine, cursorX + static_cast<float>(glyph.advance) * invEmSize);
        }

        cursorX += static_cast<float>(glyph.advance) * invEmSize;
        previousChar = unicode;
    }

    return simd_float2{std::max(maxLineWidth, maxXInLine), static_cast<float>(lineCount) * lineHeight};
}

int Renderer::writeDirectGlyphs(const char* text,
                                float posX, float posY,
                                float fontSize,
                                simd::float4 color,
                                GlyphInstanceData* destPtr)
{
    const float atlasWidth  = static_cast<float>(fontAtlas.atlas.width);
    const float atlasHeight = static_cast<float>(fontAtlas.atlas.height);
    const float scale       = fontSize / static_cast<float>(fontAtlas.metrics.emSize);
    const float lineHeight  = static_cast<float>(fontAtlas.metrics.lineHeight) * scale;
    const float ascender    = static_cast<float>(fontAtlas.metrics.ascender) * scale;

    float cursorX = posX;
    float cursorY = posY - ascender;
    uint32_t previousChar = 0;
    int glyphIndex = 0;

    const char* p = text;
    while (*p != '\0') {
        const uint32_t unicode = decodeNextUTF8(p);
        if (unicode == '\n') {
            cursorX = posX;
            cursorY -= lineHeight;
            previousChar = 0;
            continue;
        }

        if (previousChar != 0) {
            const uint64_t key = (static_cast<uint64_t>(previousChar) << 32) | static_cast<uint64_t>(unicode);
            auto kIt = fontKerning.find(key);
            if (kIt != fontKerning.end()) {
                cursorX += static_cast<float>(kIt->second.advance) * scale;
            }
        }

        auto gIt = fontGlyphs.find(unicode);
        if (gIt == fontGlyphs.end()) {
            previousChar = 0;
            continue;
        }
        const Glyph& glyph = gIt->second;

        if (glyph.planeBounds && glyph.atlasBounds) {
            const Bounds& plane = *glyph.planeBounds;
            const Bounds& atlas = *glyph.atlasBounds;

            const float x0 = cursorX + static_cast<float>(plane.left) * scale;
            const float y0 = cursorY + static_cast<float>(plane.bottom) * scale;
            const float x1 = cursorX + static_cast<float>(plane.right) * scale;
            const float y1 = cursorY + static_cast<float>(plane.top) * scale;

            const float u0 = static_cast<float>(atlas.left) / atlasWidth;
            const float u1 = static_cast<float>(atlas.right) / atlasWidth;
            const float v0 = (atlasHeight - static_cast<float>(atlas.top)) / atlasHeight;
            const float v1 = (atlasHeight - static_cast<float>(atlas.bottom)) / atlasHeight;

            destPtr[glyphIndex] = GlyphInstanceData{
                .posRect = simd_float4{x0, y0, x1, y1},
                .uvRect = simd_float4{u0, v0, u1, v1},
                .textColor = color,
                .__padding = {0, 0, 0, 0}
            };
            glyphIndex += 1;
        }

        cursorX += static_cast<float>(glyph.advance) * scale;
        previousChar = unicode;
    }

    return glyphIndex;
}

std::pair<float, float> Renderer::measureTextBounds(const char* text, float fontSize)
{
    if (!text || text[0] == '\0') return {0.0f, 0.0f};

    const float scale      = fontSize / static_cast<float>(fontAtlas.metrics.emSize);
    const float lineHeight = static_cast<float>(fontAtlas.metrics.lineHeight) * scale;

    float maxXInLine = 0.0f;
    float maxLineWidth = 0.0f;
    float cursorX = 0.0f;
    int lineCount = 1;
    uint32_t previousChar = 0;

    const char* p = text;
    while (*p != '\0') {
        const uint32_t unicode = decodeNextUTF8(p);
        if (unicode == '\n') {
            maxLineWidth = std::max(maxLineWidth, maxXInLine);
            cursorX = 0.0f;
            maxXInLine = 0.0f;
            lineCount++;
            previousChar = 0;
            continue;
        }

        if (previousChar != 0) {
            const uint64_t key = (static_cast<uint64_t>(previousChar) << 32) | static_cast<uint64_t>(unicode);
            auto kIt = fontKerning.find(key);
            if (kIt != fontKerning.end()) {
                cursorX += static_cast<float>(kIt->second.advance) * scale;
            }
        }

        auto gIt = fontGlyphs.find(unicode);
        if (gIt == fontGlyphs.end()) {
            previousChar = 0;
            continue;
        }

        const Glyph& glyph = gIt->second;
        const float glyphRight = glyph.planeBounds
            ? cursorX + static_cast<float>(glyph.planeBounds->right) * scale
            : cursorX + static_cast<float>(glyph.advance) * scale;
        maxXInLine = std::max(maxXInLine, glyphRight);
        cursorX += static_cast<float>(glyph.advance) * scale;
        previousChar = unicode;
    }

    return {std::max(maxLineWidth, maxXInLine), static_cast<float>(lineCount) * lineHeight};
}
