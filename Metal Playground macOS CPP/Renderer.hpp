//
//  Renderer.hpp
//  Metal Playground macOS CPP
//
//  Created by Rayner Tan on 21/8/25.
//

#ifndef Renderer_hpp
#define Renderer_hpp

#include <Metal/Metal.hpp>
#include <MetalKit/MetalKit.hpp>
#include <QuartzCore/CABase.h>
#include <simd/simd.h>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// MARK: - Pipeline Structs
struct AtlasUVRect {
    simd_float2 minUV; // bottom-left
    simd_float2 maxUV; // top-right
};

struct EntityVertex {
    simd_float2 position;
};

struct EntityUniforms {
    simd_float4x4 projectionMatrix;
};

struct EntityInstanceData {
    simd_float4x4 transform;   // 64 bytes
    simd_float4 color;         // 16 bytes
    simd_float4 atlasUVs;      // 16 bytes (x: minU, y: minV, z: maxU, w: maxV)
    simd_float4 sdfParams;     // 16 bytes
    uint32_t shapeType;        // 4 bytes
    uint32_t __padding[3];     // 12 bytes -> 128 bytes total
};

struct GlyphInstanceData {
    simd_float4 posRect;       // 16 bytes (x0, y0, x1, y1)
    simd_float4 uvRect;        // 16 bytes (u0, v0, u1, v1)
    simd_float4 textColor;     // 16 bytes (r, g, b, a)
    uint32_t __padding[4];     // 16 bytes -> 64 bytes total
};

struct TextFragmentUniforms {
    float distanceRange;
};

// MARK: - Text Mesh Structs
struct LocalGlyph {
    simd_float4 posRect; // x0, y0, x1, y1 (normalized by emSize)
    simd_float4 uvRect;  // u0, v0, u1, v1
};

class Renderer;

struct TextMesh {
    bool isEmpty() const { return glyphs.empty(); }

    std::pair<float, float> measureBounds(float fontSize) const {
        return {unscaledSize.x * fontSize, unscaledSize.y * fontSize};
    }

    const std::string& getText() const { return text; }

private:
    friend class Renderer;
    std::string text;
    std::vector<LocalGlyph> glyphs;
    simd_float2 unscaledSize = {0.0f, 0.0f};
};

// MARK: - Font Atlas Structs
struct AtlasMetrics {
    std::string type;
    float distanceRange;
    float size;
    int width;
    int height;
    std::string yOrigin;
};

struct FontMetrics {
    float emSize;
    float lineHeight;
    float ascender;
    float descender;
    float underlineY;
    float underlineThickness;
};

struct Bounds {
    float left;
    float bottom;
    float right;
    float top;
};

struct Glyph {
    int unicode;
    float advance;
    std::optional<Bounds> planeBounds;
    std::optional<Bounds> atlasBounds;
};

struct Kerning {
    int unicode1;
    int unicode2;
    float advance;
};

struct FontAtlas {
    AtlasMetrics atlas;
    FontMetrics metrics;
    std::vector<Glyph> glyphs;
    std::vector<Kerning> kerning;
};

class Renderer
{
public:
    Renderer( MTL::Device* pDevice, MTK::View* pView );
    ~Renderer();
    void draw( MTK::View* pView );
    void drawableSizeWillChange( MTK::View* pView, CGSize size );

    // MARK: - External Helpers
    CGSize readScreenSize();
    float readTime();
    static inline simd_float4 colorFromBytes(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
        const float scale = 1.0f / 255.0f;
        return {
            static_cast<float>(r) * scale,
            static_cast<float>(g) * scale,
            static_cast<float>(b) * scale,
            static_cast<float>(a) * scale,
        };
    }
    std::pair<float, float> measureTextBounds(const char* text, float fontSize);

    // MARK: - Public Draw Functions
    // Atlas
    void drawSprite(const char* spriteName, float x, float y, float width, float height, uint8_t r, uint8_t g, uint8_t b, uint8_t a, float rotationRadians = 0.0f);
    void drawSprite(const char* spriteName, float x, float y, float width, float height, simd_float4 color, float rotationRadians = 0.0f);

    // Core Morph
    void drawMorph(float x, float y, float width, float height, float cornerRadius, simd_float4 color, float rotationRadians = 0.0f);
    void drawMorphLines(float x, float y, float width, float height, float cornerRadius, float thickness, simd_float4 color, float rotationRadians = 0.0f);

    // Backwards Compatible Wrappers
    void drawEntityCircle(float x, float y, float radius, uint8_t r, uint8_t g, uint8_t b, uint8_t a);
    void drawEntityCircle(float x, float y, float radius, simd_float4 color);

    void drawEntityCircleLines(float x, float y, float radius, float thickness, uint8_t r, uint8_t g, uint8_t b, uint8_t a);
    void drawEntityCircleLines(float x, float y, float radius, float thickness, simd_float4 color);

    void drawEntityLine(float x1, float y1, float x2, float y2, float thickness, uint8_t r, uint8_t g, uint8_t b, uint8_t a);
    void drawEntityLine(float x1, float y1, float x2, float y2, float thickness, simd_float4 color);

    void drawEntityRect(float x, float y, float width, float height, uint8_t r, uint8_t g, uint8_t b, uint8_t a);
    void drawEntityRect(float x, float y, float width, float height, simd_float4 color);

    void drawEntityRoundedRect(float x, float y, float width, float height, float cornerRadius, uint8_t r, uint8_t g, uint8_t b, uint8_t a);
    void drawEntityRoundedRect(float x, float y, float width, float height, float cornerRadius, simd_float4 color);

    void drawEntityRectLines(float x, float y, float width, float height, float thickness, uint8_t r, uint8_t g, uint8_t b, uint8_t a);
    void drawEntityRectLines(float x, float y, float width, float height, float thickness, simd_float4 color);

    // Text Mesh Building (Explicit Caller-Owned Cache)
    TextMesh makeTextMesh(const char* text);
    void updateTextMesh(TextMesh& mesh, const char* text);

    // Text Drawing (Cached Instanced Path & Zero-Allocation Direct Instanced Path)
    void drawText(const TextMesh& mesh, float posX, float posY, float fontSize, simd::float4 color);
    void drawText(const char* text, float posX, float posY, float fontSize, simd::float4 color);

    // MARK: - For debugging
    CFTimeInterval lastRenderTimestamp = 0;
    int renderFrameCount = 0;
    double reportedFPS = 0;
    std::function<void(double)> onFramePresented = nullptr;

private:
    simd_float4x4 projectionMatrix = matrix_identity_float4x4;
    CGSize screenSize = {0.0f, 0.0f};

    MTL::Device* device;
    MTL::CommandQueue* commandQueue;

    static const int maxBuffersInFlight = 3;
    dispatch_semaphore_t inFlightSemaphore;
    int triBufferIndex = 0;

    // MARK: - ENTITY PIPELINE VARS
    MTL::RenderPipelineState* entityPipelineState = nullptr;
    MTL::Buffer* entityVertexBuffer = nullptr;
    MTL::Buffer* entityTriInstanceBuffer = nullptr;
    int entityTriInstanceBufferOffset = 0;
    EntityInstanceData* entityInstancesPtr = nullptr;
    const int entityMaxInstanceCount = 150000;
    int entityInstanceCount = 0;

    const EntityVertex entityBaseSquareVertices[4] = {
        EntityVertex{.position = {-0.5f, -0.5f}},
        EntityVertex{.position = { 0.5f, -0.5f}},
        EntityVertex{.position = {-0.5f,  0.5f}},
        EntityVertex{.position = { 0.5f,  0.5f}}
    };

    EntityUniforms entityUniforms = EntityUniforms{.projectionMatrix = matrix_identity_float4x4};

    // TODO: Use Argument buffers to pass multiple texture atlases?
    MTL::Texture* mainAtlasTexture = nullptr;
    std::map<std::string, AtlasUVRect> mainAtlasUVRects;
    MTL::SamplerState* atlasSamplerState = nullptr;

    // MARK: - TEXT PIPELINE VARS
    MTL::Texture* fontTexture = nullptr;
    FontAtlas fontAtlas;
    std::map<uint32_t, Glyph> fontGlyphs;
    std::map<uint64_t, Kerning> fontKerning;

    MTL::RenderPipelineState* textPipelineState = nullptr;
    MTL::SamplerState* textSamplerState = nullptr;
    MTL::Buffer* textTriInstanceBuffer = nullptr;
    const int textMaxGlyphCount = 2097152;
    int textTriInstanceBufferOffset = 0;
    GlyphInstanceData* textGlyphInstancesPtr = nullptr;
    int textGlyphCount = 0;

    // MARK: - Draw Command Batching
    enum DrawBatchType {
        drawbatchtype_none = 0,
        drawbatchtype_entity = 1,
        drawbatchtype_text = 2,
        drawbatchtype_count = 3,
    };
    struct DrawBatch {
        DrawBatchType type;
        int startIndex;
        int count;
    };
    DrawBatch* drawBatchesArr = nullptr;
    int drawBatchCount = 0;
    const int drawBatchMaxCount = 1024;
    DrawBatchType curDrawBatchType = drawbatchtype_none;
    int nextStartIndexForTypePtr[drawbatchtype_count];
    int strideSizesPtr[drawbatchtype_count];

    // MARK: - GAME RELATED
    CFTimeInterval lastFrameTimestamp = 0;
    float time = 0.0f;

    void buildEntityBuffers();
    void buildTextBuffers();
    void updateTriBufferStates();
    void buildEntityPipeline(MTL::PixelFormat pixelFormat);
    void buildTextPipeline(MTL::PixelFormat pixelFormat);
    void loadAtlasTextureAndUV(const std::string& filename);
    void loadTextInfoAndTexture();

    // MARK: - Draw Helpers
    inline int addToDrawBatchAndGetAdjustedIndex(DrawBatchType type, int increment);

    simd_float2 buildLocalGlyphs(const char* text, std::vector<LocalGlyph>& glyphs);
    int writeDirectGlyphs(const char* text, float posX, float posY, float fontSize, simd::float4 color, GlyphInstanceData* destPtr);
};

#endif /* Renderer_hpp */
