//
//  Renderer.swift
//
//  Created by Rayner Tan on 25/7/25.
//

import MetalKit

// MARK: - Pipeline Structs
struct AtlasUVRect {
    var minUV: SIMD2<Float> // bottom-left
    var maxUV: SIMD2<Float> // top-right
}

struct EntityVertex {
    var position: SIMD2<Float>
}

struct EntityUniforms {
    var projectionMatrix: float4x4
}

struct EntityInstanceData {
    var transform: simd_float4x4  // 64 bytes
    var color: SIMD4<Float>       // 16 bytes
    var atlasUVs: SIMD4<Float>    // 16 bytes (x: minU, y: minV, z: maxU, w: maxV)
    var sdfParams: SIMD4<Float>   // 16 bytes
    var shapeType: UInt32         // 4  bytes
    var __padding: (UInt32, UInt32, UInt32) = (0,0,0) // 12 bytes
}

struct GlyphInstanceData {
    var posRect: SIMD4<Float>            // 16 bytes (x0, y0, x1, y1)
    var uvRect: SIMD4<Float>             // 16 bytes (u0, v0, u1, v1)
    var textColor: SIMD4<Float>          // 16 bytes (r, g, b, a)
    var __padding: SIMD4<UInt32> = .zero // 16 bytes -> 64 bytes total
}

struct TextFragmentUniforms {
    var distanceRange: Float
}


// MARK: - Renderer Class
class Renderer: NSObject, MTKViewDelegate {
    private var projectionMatrix = matrix_identity_float4x4
    private(set) var screenSize: CGSize = .zero
    
    private let device: MTLDevice
    private let commandQueue: MTLCommandQueue

    private static let maxBuffersInFlight = 3
    private let inFlightSemaphore: DispatchSemaphore
    private var triBufferIndex = 0
    
    // MARK: - For debugging
    private var lastRenderTimestamp: CFTimeInterval = 0
    private var renderFrameCount: Int = 0
    var reportedFPS: Double = 0   // so GameViewController can read it
    var onFramePresented: ((Double) -> Void)?

    
    // TODO: Use Arguement buffers to pass multiple texture atlasses?
    private let mainAtlasTexture: MTLTexture
    private var mainAtlasUVRects: [String: AtlasUVRect] = [:]
    private let atlasSamplerState: MTLSamplerState
    
    
    // MARK: - ENTITY PIPELINE VARs
    private var entityPipelineState: MTLRenderPipelineState
    private var entityVertexBuffer: MTLBuffer
    private var entityTriInstanceBuffer: MTLBuffer
    private var entityTriInstanceBufferOffset = 0
    private var entityInstancesPtr: UnsafeMutablePointer<EntityInstanceData>
    private let entityMaxInstanceCount = 50000
    private var entityInstanceCount = 0
    
    private let entityBaseSquareVertices: [EntityVertex] = [
        EntityVertex(position: [-0.5, -0.5]),
        EntityVertex(position: [0.5, -0.5]),
        EntityVertex(position: [-0.5, 0.5]),
        EntityVertex(position: [0.5, 0.5])
    ]
    
    private var entityUniforms = EntityUniforms(projectionMatrix: matrix_identity_float4x4)
    
    
    // MARK: - TEXT PIPELINE VARS
    private let fontTexture: MTLTexture
    private let fontAtlas: FontAtlas
    private var fontGlyphs = [UInt32: Glyph]()
    private var fontKerning = [UInt64: Kerning]()
    
    private let textPipelineState: MTLRenderPipelineState
    private let textSamplerState: MTLSamplerState
    private let textTriInstanceBuffer: MTLBuffer
    private let textMaxGlyphCount: Int = 131072
    private var textTriInstanceBufferOffset = 0
    private var textGlyphInstancesPtr: UnsafeMutablePointer<GlyphInstanceData>
    private var textGlyphCount = 0
    
    
    // MARK: - Draw Command Batching
    enum DrawBatchType: Int {
        case none = 0
        case entity = 1
        case text = 2
        case count = 3
    }
    struct DrawBatch {
        var type: DrawBatchType
        var startIndex: Int
        var count: Int
    }
    private var drawBatchesPtr: UnsafeMutablePointer<DrawBatch>
    private var drawBatchCount: Int = 0
    private let drawBatchMaxCount: Int = 1024
    private var curDrawBatchType: DrawBatchType = .none
    // TODO: try (Int, Int, Int) = (0, 0, 0), see if that speeds things up.
    private var nextStartIndexForTypePtr: UnsafeMutablePointer<Int>
    private let strideSizesPtr: UnsafeMutablePointer<Int>
    
    
    
    // MARK: - GAME RELATED
    private var lastFrameTimestamp: CFTimeInterval = 0
    private(set) var time: Float = 0
    
    // MARK: - INIT
    init?(mtkView: MTKView) {
        // TODO: Figure out how to assert the padding and stride of the shader structs too!
        assert(MemoryLayout<EntityInstanceData>.stride == 128);
        assert(MemoryLayout<GlyphInstanceData>.stride == 64);
        
        self.inFlightSemaphore = DispatchSemaphore(value: Self.maxBuffersInFlight)
        
        self.drawBatchesPtr = .allocate(capacity: self.drawBatchMaxCount)
        self.nextStartIndexForTypePtr = .allocate(capacity: DrawBatchType.count.rawValue)
        self.nextStartIndexForTypePtr.initialize(repeating: 0, count: DrawBatchType.count.rawValue)
        self.strideSizesPtr = .allocate(capacity: DrawBatchType.count.rawValue)
        self.strideSizesPtr.initialize(repeating: 0, count: DrawBatchType.count.rawValue)
        self.strideSizesPtr[DrawBatchType.entity.rawValue] = MemoryLayout<EntityInstanceData>.stride
        self.strideSizesPtr[DrawBatchType.text.rawValue] = MemoryLayout<GlyphInstanceData>.stride

        guard let device = mtkView.device else { fatalError("Unable to obtain MTLDevice from MTKView") }
        self.device = device
        guard let cmdQueue = device.makeCommandQueue() else { fatalError("Unable to obtain MTLCommandQueue from MTLDevice") }
        self.commandQueue = cmdQueue
        
        // Build Entity Buffers
        (self.entityVertexBuffer, self.entityTriInstanceBuffer) = Self.buildEntityBuffers(device: device, vertices: entityBaseSquareVertices, maxCount: entityMaxInstanceCount)
        self.entityInstancesPtr = UnsafeMutableRawPointer(entityTriInstanceBuffer.contents()).bindMemory(to: EntityInstanceData.self, capacity: entityMaxInstanceCount)
        
        // Build Text Buffers
        self.textTriInstanceBuffer = Self.buildTextBuffers(device: device, maxGlyphs: textMaxGlyphCount)
        self.textGlyphInstancesPtr = UnsafeMutableRawPointer(textTriInstanceBuffer.contents()).bindMemory(to: GlyphInstanceData.self, capacity: textMaxGlyphCount)

        // Build Pipelines & Descriptors & Misc
        (self.entityPipelineState, self.atlasSamplerState) = Self.buildEntityPipeline(device: device, mtkView: mtkView)
        (self.textPipelineState, self.textSamplerState) = Self.buildTextPipeline(device: device, mtkView: mtkView)
        
        // Load Textures & Fonts
        self.mainAtlasTexture = Renderer.loadTexture(device: device, name: "main_atlas")
        self.mainAtlasUVRects = Renderer.loadAtlasUV(named: "main_atlas")
        let fontName = "roboto"
        (self.fontAtlas, self.fontTexture) = Self.loadFontAtlas(device: device, fontName: fontName)
        (self.fontGlyphs, self.fontKerning) = Self.preprocessFontData(fontAtlas: fontAtlas)

        
        super.init()
        
        if mtkView.drawableSize.width > 0 && mtkView.drawableSize.height > 0 {
            self.mtkView(mtkView, drawableSizeWillChange: mtkView.drawableSize)
        }
    }
    
    deinit {
        drawBatchesPtr.deallocate()
        nextStartIndexForTypePtr.deallocate()
        strideSizesPtr.deallocate()
    }
    
    private class func buildEntityBuffers(device: MTLDevice, vertices entityBaseSquareVertices: [EntityVertex], maxCount entityMaxInstanceCount: Int) -> (MTLBuffer, MTLBuffer) {
        guard let entityVertexBuffer = device.makeBuffer(
            bytes: entityBaseSquareVertices,
            length: entityBaseSquareVertices.count * MemoryLayout<EntityVertex>.stride,
            options: []) else { fatalError("Unable to create vertex buffer for entities") }
        entityVertexBuffer.label = "Entity Square Vertex Buffer"
        
        let entityTriInstanceBufferSize = MemoryLayout<EntityInstanceData>.stride * entityMaxInstanceCount * maxBuffersInFlight
        guard let entityTriInstanceBuffer = device.makeBuffer(
            length: entityTriInstanceBufferSize,
            options: [MTLResourceOptions.storageModeShared]) else { fatalError("Unable to create tri instance buffer for entities") }
        entityTriInstanceBuffer.label = "Entity Tri Instance Buffer"
        
        return (entityVertexBuffer, entityTriInstanceBuffer)
    }
    
    private class func buildTextBuffers(device: MTLDevice, maxGlyphs glyphBufferCapacity: Int) -> MTLBuffer {
            let textTriInstanceBufferSize = MemoryLayout<GlyphInstanceData>.stride * glyphBufferCapacity * maxBuffersInFlight
            guard let textTriInstanceBuffer = device.makeBuffer(
                length: textTriInstanceBufferSize,
                options: [MTLResourceOptions.storageModeShared]) else { fatalError("Unable to create instance buffer for text") }
            textTriInstanceBuffer.label = "Text Tri Instance Buffer"
            
            return textTriInstanceBuffer
        }
    
    private func updateTriBufferStates() {
        triBufferIndex = (triBufferIndex + 1) % Self.maxBuffersInFlight
        
        entityTriInstanceBufferOffset = MemoryLayout<EntityInstanceData>.stride * entityMaxInstanceCount * triBufferIndex
        entityInstancesPtr = UnsafeMutableRawPointer(entityTriInstanceBuffer.contents()).advanced(by: entityTriInstanceBufferOffset).bindMemory(to: EntityInstanceData.self, capacity: entityMaxInstanceCount)
        
        textTriInstanceBufferOffset = MemoryLayout<GlyphInstanceData>.stride * textMaxGlyphCount * triBufferIndex
        textGlyphInstancesPtr = UnsafeMutableRawPointer(textTriInstanceBuffer.contents()).advanced(by: textTriInstanceBufferOffset).bindMemory(to: GlyphInstanceData.self, capacity: textMaxGlyphCount)
    }
    
    private class func buildEntityPipeline(device: MTLDevice, mtkView: MTKView) -> (MTLRenderPipelineState, MTLSamplerState) {
        guard let library = device.makeDefaultLibrary() else {
            fatalError("Unable to get default library")
        }
        
        let entityPipelineDescriptor = MTLRenderPipelineDescriptor()
        entityPipelineDescriptor.vertexFunction = library.makeFunction(name: "vertex_entity")
        entityPipelineDescriptor.fragmentFunction = library.makeFunction(name: "fragment_entity")
        
        // Enable alpha blending
        let colorAttachment = entityPipelineDescriptor.colorAttachments[0]!
        colorAttachment.pixelFormat = mtkView.colorPixelFormat
        colorAttachment.isBlendingEnabled = true
        colorAttachment.rgbBlendOperation = .add
        colorAttachment.alphaBlendOperation = .add
        colorAttachment.sourceRGBBlendFactor = .sourceAlpha
        colorAttachment.destinationRGBBlendFactor = .oneMinusSourceAlpha
        colorAttachment.sourceAlphaBlendFactor = .sourceAlpha
        colorAttachment.destinationAlphaBlendFactor = .oneMinusSourceAlpha
        
        guard let entityPipelineState = try? device.makeRenderPipelineState(descriptor: entityPipelineDescriptor) else {
            fatalError("Unable to create entity pipeline state")
        }
        
        let atlasSamplerDescriptor = MTLSamplerDescriptor()
        atlasSamplerDescriptor.minFilter = .linear
        atlasSamplerDescriptor.magFilter = .nearest // NOTE: linear can cause some bleeding from neighbouring edges in atlas.
        atlasSamplerDescriptor.mipFilter = .linear
        guard let atlasSamplerState = device.makeSamplerState(descriptor: atlasSamplerDescriptor) else { fatalError("Unable to create atlas sampler state") }
        
        return (entityPipelineState, atlasSamplerState)
    }
    
    private class func buildTextPipeline(device: MTLDevice, mtkView: MTKView) -> (MTLRenderPipelineState, MTLSamplerState) {
        guard let library = device.makeDefaultLibrary() else { fatalError("Unable to get default library") }
        
        let pipelineDescriptor = MTLRenderPipelineDescriptor()
        pipelineDescriptor.vertexFunction = library.makeFunction(name: "vertex_text")
        pipelineDescriptor.fragmentFunction = library.makeFunction(name: "fragment_text")
        
        // Enable alpha blending
        let colorAttachment = pipelineDescriptor.colorAttachments[0]!
        colorAttachment.pixelFormat = mtkView.colorPixelFormat
        colorAttachment.isBlendingEnabled = true
        colorAttachment.rgbBlendOperation = .add
        colorAttachment.alphaBlendOperation = .add
        colorAttachment.sourceRGBBlendFactor = .sourceAlpha
        colorAttachment.destinationRGBBlendFactor = .oneMinusSourceAlpha
        colorAttachment.sourceAlphaBlendFactor = .sourceAlpha
        colorAttachment.destinationAlphaBlendFactor = .oneMinusSourceAlpha
        
        guard let textPipelineState = try? device.makeRenderPipelineState(descriptor: pipelineDescriptor) else {
            fatalError("Unable to create text pipeline state")
        }
        
        let textSamplerDescriptor = MTLSamplerDescriptor()
        textSamplerDescriptor.minFilter = .linear
        textSamplerDescriptor.magFilter = .linear
        textSamplerDescriptor.mipFilter = .linear
        guard let textSamplerState = device.makeSamplerState(descriptor: textSamplerDescriptor) else { fatalError("Unable to create text sampler state") }
        
        return (textPipelineState, textSamplerState)
    }
    
    private class func loadTexture(device: MTLDevice, name: String) -> MTLTexture {
        let textureLoader = MTKTextureLoader(device: device)
        let url = Bundle.main.url(forResource: name, withExtension: "png")!
        let options: [MTKTextureLoader.Option: Any] = [.SRGB: false]
        
        do {
            return try textureLoader.newTexture(URL: url, options: options)
        } catch {
            fatalError("Failed to load texture: \(error)")
        }
    }
    
    private class func loadAtlasUV(named filename: String) -> [String: AtlasUVRect] {
        guard let url = Bundle.main.url(forResource: filename, withExtension: "txt") else {
            fatalError("Atlas file not found.")
        }
        
        let contents = try! String(contentsOf: url, encoding: .utf8)
        let allLines = contents.split(whereSeparator: { $0.isNewline })
        let textureSize: Float
        
        if let firstLine = allLines.first {
            let headerParts = firstLine.split(separator: " ")
            assert(headerParts.count == 2, "The atlas metadata file format is incorrect. Expected only 2 fields on first line.")
            let spriteCount = Int(headerParts[0]) ?? 0
            assert(allLines.count == spriteCount + 1, "The number of sprite entries in the atlas metadata file does not match the number of lines in the atlas metadata.")
            textureSize = Float(headerParts[1]) ?? 0.0
        } else { textureSize = 0.0 }

        // Drop the first line so the rest of the code works as usual
        let lines = allLines.dropFirst()
        
        var atlasUV = [String: AtlasUVRect]()
        
        for line in lines {
            let parts = line.split(separator: " ")
            guard parts.count == 5 else { continue }
            
            let name = String(parts[0])
            let x = Float(parts[1])!
            let y = Float(parts[2])!
            let w = Float(parts[3])!
            let h = Float(parts[4])!
            
            let minUV = SIMD2<Float>(x / textureSize, y / textureSize)
            let maxUV = SIMD2<Float>((x + w) / textureSize, (y + h) / textureSize)
            
            atlasUV[name] = AtlasUVRect(minUV: minUV, maxUV: maxUV)
        }
        
        return atlasUV
    }
    
    private class func loadFontAtlas(device: MTLDevice, fontName: String) -> (FontAtlas, MTLTexture) {
        // Load JSON
        guard let jsonURL = Bundle.main.url(forResource: fontName, withExtension: "json") else {
            fatalError("Font atlas JSON file not found: \(fontName).json")
        }
        let jsonData = try! Data(contentsOf: jsonURL)
        let fontAtlas = try! JSONDecoder().decode(FontAtlas.self, from: jsonData)
        
        // Load PNG Texture
        let textureLoader = MTKTextureLoader(device: device)
        let options: [MTKTextureLoader.Option: Any] = [
            .SRGB: false, // NOTE: Specify non SRGB, since the font image is data, not to be influenced by colour space.
            .textureUsage : MTLTextureUsage.shaderRead.rawValue,
            .textureStorageMode : MTLStorageMode.shared.rawValue,
        ]
        guard let textureURL = Bundle.main.url(forResource: fontName, withExtension: "png") else {
            fatalError("Font atlas texture not found: \(fontName).png")
        }
        let texture = try! textureLoader.newTexture(URL: textureURL, options: options)
        
        return (fontAtlas, texture)
    }
    
    private class func preprocessFontData(fontAtlas: FontAtlas) -> ([UInt32: Glyph], [UInt64: Kerning]) {
        var glyphs = [UInt32: Glyph]()
        var kerning = [UInt64: Kerning]()
        
        for glyph in fontAtlas.glyphs {
            glyphs[UInt32(glyph.unicode)] = glyph
        }
        for kern in fontAtlas.kerning {
            // Combine the two unicode values into a single key for dictionary lookup
            let key = (UInt64(kern.unicode1) << 32) | UInt64(kern.unicode2)
            kerning[key] = kern
        }
        
        return (glyphs, kerning)
    }
    
    
    
    // MARK: - DRAW FUNCTION
    func draw(in view: MTKView) {
        _ = inFlightSemaphore.wait(timeout: DispatchTime.distantFuture)
        
        if let commandBuffer = commandQueue.makeCommandBuffer() {
            
            let semaphore = inFlightSemaphore
            commandBuffer.addCompletedHandler { (_ commandBuffer) -> Swift.Void in
                semaphore.signal()
            }
            
            self.updateTriBufferStates()
            drawBatchCount = 0
            for index in 0..<DrawBatchType.count.rawValue { self.nextStartIndexForTypePtr[index] = 0 }
            curDrawBatchType = .none
            entityInstanceCount = 0
            textGlyphCount = 0

            
            let now = CACurrentMediaTime()
            if lastFrameTimestamp > 0 {
                time += Float(min(now - lastFrameTimestamp, 0.1))
            }
            lastFrameTimestamp = now
            RendererTester.testUpdateGameState(renderer: self)
            
            /// Delay getting the currentRenderPassDescriptor until we absolutely need it to avoid
            ///   holding onto the drawable and blocking the display pipeline any longer than necessary
            let renderPassDescriptor = view.currentRenderPassDescriptor
            if let renderPassDescriptor = renderPassDescriptor, let encoder = commandBuffer.makeRenderCommandEncoder(descriptor: renderPassDescriptor) {
                encoder.label = "Primary Render Encoder"
                
                // NON-COLLIDING UNIFORMS OUTSIDE THE LOOP to avoid redundnat command encodings
                // Entity uses Vertex Buffer Index 2. Text never touches Index 2.
                encoder.setVertexBytes(&entityUniforms,
                                       length: MemoryLayout<EntityUniforms>.stride,
                                       index: BufferIndex.uniforms.rawValue)
                
                // Text uses Fragment Buffer Index 0. Entity uses no fragment buffers.
                // (Note: Fragment buffers are a separate binding table from Fragment textures/samplers!)
                var textUniforms = TextFragmentUniforms(distanceRange: Float(fontAtlas.atlas.distanceRange))
                encoder.setFragmentBytes(&textUniforms,
                                         length: MemoryLayout<TextFragmentUniforms>.stride,
                                         index: 0)
                
                for batchIndex in 0..<drawBatchCount {
                    let batch = self.drawBatchesPtr[batchIndex]
                    assert(batch.count > 0)
                    assert(batch.startIndex >= 0)
                    switch batch.type {
                    case .count:
                        fatalError("Draw Batch with type count, should never be implemented")
                    case .none:
                        fatalError("Draw Batch with type none")
                        
                    case .entity:
                        encoder.setRenderPipelineState(entityPipelineState)
                        encoder.setVertexBuffer(entityVertexBuffer, offset: 0, index: BufferIndex.vertices.rawValue)
                        
                        encoder.setVertexBuffer(entityTriInstanceBuffer,
                                                offset: entityTriInstanceBufferOffset + (MemoryLayout<EntityInstanceData>.stride * batch.startIndex),
                                                index: BufferIndex.instances.rawValue)
                        
                        encoder.setFragmentTexture(mainAtlasTexture, index: 0)
                        encoder.setFragmentSamplerState(atlasSamplerState, index: 0)
                        encoder.drawPrimitives(type: .triangleStrip,
                                               vertexStart: 0,
                                               vertexCount: entityBaseSquareVertices.count,
                                               instanceCount: batch.count)
                        
                    case .text:
                        encoder.setRenderPipelineState(textPipelineState)
                        encoder.setVertexBuffer(textTriInstanceBuffer,
                                                offset: textTriInstanceBufferOffset + (MemoryLayout<GlyphInstanceData>.stride * batch.startIndex),
                                                index: TextBufferIndex.vertices.rawValue)
                        var projectionMatrix = projectionMatrix
                        encoder.setVertexBytes(&projectionMatrix, length: MemoryLayout<float4x4>.stride, index: TextBufferIndex.projectionMatrix.rawValue)
                        
                        encoder.setFragmentTexture(fontTexture, index: 0)
                        encoder.setFragmentSamplerState(textSamplerState, index: 0)
                        
                        encoder.drawPrimitives(type: .triangleStrip,
                                               vertexStart: 0,
                                               vertexCount: 4,
                                               instanceCount: batch.count)
                    }
                }
                
                encoder.endEncoding()
                if let drawable = view.currentDrawable {
                    commandBuffer.present(drawable)
                    
                    // NOTE: For debugging
                    let now = CACurrentMediaTime()
                    if lastRenderTimestamp == 0 {
                        lastRenderTimestamp = now
                    }
                    renderFrameCount += 1
                    let delta = now - lastRenderTimestamp
                    if delta >= 1.0 {
                        reportedFPS = Double(renderFrameCount) / delta
                        lastRenderTimestamp = now
                        renderFrameCount = 0
                    }
                    
                    onFramePresented?(reportedFPS)
                }
            }
            
            commandBuffer.commit()
        }
    }
    
    func mtkView(_ view: MTKView, drawableSizeWillChange size: CGSize) {
        print("drawableSizeWillChange called, \(size.debugDescription)")
        screenSize = size
        projectionMatrix = float4x4.pixelSpaceProjection(screenWidth: Float(size.width), screenHeight: Float(size.height))
        entityUniforms = EntityUniforms(projectionMatrix: projectionMatrix)
    }
    
    @inline(__always)
    func colorFromBytes(r: UInt8, g: UInt8, b: UInt8, a: UInt8) -> SIMD4<Float> {
        let scale: Float = 1.0 / 255.0
        return SIMD4(Float(r) * scale, Float(g) * scale, Float(b) * scale, Float(a) * scale)
    }
    
    /// NOTE: offsets must be 256 byte aligned on iOS platforms. Hence we pad the structs to be factor of 256, and then modulo to figure out the offsets
    /// for the next starting index. We then store it for future reference. This has some over-head costs but is necessary in order to maintain the flexibility
    /// of interleaved draw calls across the pipelines.
    @inline(__always)
    private func addToDrawBatchAndGetAdjustedIndex(type: DrawBatchType, increment: Int) -> Int {
        var nextStartIndex: Int = nextStartIndexForTypePtr[type.rawValue]
        let batchIndex = drawBatchCount
        let curType = curDrawBatchType
        
        // Fast path: return early
        if curType == type {
            let newEndIndex = nextStartIndex + increment
            precondition(type == .entity ? newEndIndex <= entityMaxInstanceCount : newEndIndex <= textMaxGlyphCount,
                         "Buffer overflow for batch type \(type)")
            drawBatchesPtr[batchIndex - 1].count += increment
            nextStartIndexForTypePtr[type.rawValue] = newEndIndex
            return nextStartIndex
        }
        
        // Infrequent path: switching types
        let alignmentSize: Int = 256
        let alignmentCount = alignmentSize / strideSizesPtr[type.rawValue]
        let misalignment = nextStartIndex % alignmentCount
        
        if misalignment != 0 {
            nextStartIndex += alignmentCount - misalignment
        }
        
        let newEndIndex = nextStartIndex + increment
        precondition(drawBatchCount < drawBatchMaxCount, "Exceeded drawBatchMaxCount")
        precondition(type == .entity ? newEndIndex <= entityMaxInstanceCount : newEndIndex <= textMaxGlyphCount,
                     "Buffer overflow for batch type \(type)")
        
        curDrawBatchType = type
        drawBatchesPtr[batchIndex] = DrawBatch(type: type, startIndex: nextStartIndex, count: increment)
        drawBatchCount += 1
        
        nextStartIndexForTypePtr[type.rawValue] = newEndIndex
        return nextStartIndex
    }
    
    // MARK: - ATLAS DRAWING FUNCTIONS
    func drawSprite(spriteName: String, x: Float, y: Float, width: Float, height: Float, r: UInt8, g: UInt8, b: UInt8, a: UInt8, rotationRadians: Float = 0) {
        drawSprite(spriteName: spriteName, x: x, y: y, width: width, height: height, color: colorFromBytes(r: r, g: g, b: b, a: a), rotationRadians: rotationRadians)
    }
    func drawSprite(spriteName: String, x: Float, y: Float, width: Float, height: Float, color: SIMD4<Float>, rotationRadians: Float = 0) {
        // TODO: Handle if from another atlas
        let index = addToDrawBatchAndGetAdjustedIndex(type: .entity, increment: 1)
        guard let uvRect = mainAtlasUVRects[spriteName] else {
            assertionFailure("Missing sprite: \(spriteName)")
            return
        }
        entityInstancesPtr[index] = EntityInstanceData(
            transform: float4x4(tx: x, ty: y, scaleX: width, scaleY: height, rotationZ: rotationRadians),
            color: color,
            atlasUVs: SIMD4<Float>(uvRect.minUV.x, uvRect.minUV.y, uvRect.maxUV.x, uvRect.maxUV.y), // Pass UVs here
            sdfParams: .zero,
            shapeType: ShapeType.atlas.rawValue)
        entityInstanceCount += 1
    }
    
    // MARK: - PRIMITIVE DRAWING FUNCTIONS
    func drawMorph(x: Float, y: Float, width: Float, height: Float, cornerRadius: Float, color: SIMD4<Float>, rotationRadians: Float = 0) {
        let index = addToDrawBatchAndGetAdjustedIndex(type: .entity, increment: 1)
        entityInstancesPtr[index] = EntityInstanceData(
            transform: float4x4(tx: x, ty: y, scaleX: width, scaleY: height, rotationZ: rotationRadians),
            color: color,
            atlasUVs: .zero,
            sdfParams: SIMD4<Float>(width / 2.0, height / 2.0, cornerRadius, 0),
            shapeType: ShapeType.roundBoxSDF.rawValue,
            __padding: (0, 0, 0)
        )
        entityInstanceCount += 1
    }
    
    func drawMorphLines(x: Float, y: Float, width: Float, height: Float, cornerRadius: Float, thickness: Float, color: SIMD4<Float>, rotationRadians: Float = 0) {
        let index = addToDrawBatchAndGetAdjustedIndex(type: .entity, increment: 1)
        entityInstancesPtr[index] = EntityInstanceData(
            transform: float4x4(tx: x, ty: y, scaleX: width, scaleY: height, rotationZ: rotationRadians),
            color: color,
            atlasUVs: .zero,
            sdfParams: SIMD4<Float>(width / 2.0, height / 2.0, cornerRadius, thickness),
            shapeType: ShapeType.roundBoxSDFLines.rawValue,
            __padding: (0, 0, 0)
        )
        entityInstanceCount += 1
    }
    
    // Circles
    func drawEntityCircle(x: Float, y: Float, radius: Float, r: UInt8, g: UInt8, b: UInt8, a: UInt8) {
        drawMorph(x: x, y: y, width: radius * 2, height: radius * 2, cornerRadius: radius, color: colorFromBytes(r: r, g: g, b: b, a: a))
    }
    func drawEntityCircle(x: Float, y: Float, radius: Float, color: SIMD4<Float>) {
        drawMorph(x: x, y: y, width: radius * 2, height: radius * 2, cornerRadius: radius, color: color)
    }
    
    func drawEntityCircleLines(x: Float, y: Float, radius: Float, thickness: Float, r: UInt8, g: UInt8, b: UInt8, a: UInt8) {
        drawMorphLines(x: x, y: y, width: radius * 2, height: radius * 2, cornerRadius: radius, thickness: thickness, color: colorFromBytes(r: r, g: g, b: b, a: a))
    }
    func drawEntityCircleLines(x: Float, y: Float, radius: Float, thickness: Float, color: SIMD4<Float>) {
        drawMorphLines(x: x, y: y, width: radius * 2, height: radius * 2, cornerRadius: radius, thickness: thickness, color: color)
    }
    
    // Lines (Automatically calculates rotation and pipes to morph)
    func drawEntityLine(x1: Float, y1: Float, x2: Float, y2: Float, thickness: Float, r: UInt8, g: UInt8, b: UInt8, a: UInt8) {
        drawEntityLine(x1: x1, y1: y1, x2: x2, y2: y2, thickness: thickness, color: colorFromBytes(r: r, g: g, b: b, a: a))
    }
    func drawEntityLine(x1: Float, y1: Float, x2: Float, y2: Float, thickness: Float, color: SIMD4<Float>) {
        let dx = x2 - x1
        let dy = y2 - y1
        let length = sqrt(dx * dx + dy * dy)
        let angle = atan2(dy, dx)
        let cx = (x1 + x2) * 0.5
        let cy = (y1 + y2) * 0.5
        
        drawMorph(x: cx, y: cy, width: length, height: thickness, cornerRadius: 0, color: color, rotationRadians: angle)
    }
    
    // Rects (Shifts X/Y anchor by half-width/height to maintain legacy top-left bounding logic)
    func drawEntityRect(x: Float, y: Float, width: Float, height: Float, r: UInt8, g: UInt8, b: UInt8, a: UInt8) {
        drawMorph(x: x + (width / 2.0), y: y + (height / 2.0), width: width, height: height, cornerRadius: 0, color: colorFromBytes(r: r, g: g, b: b, a: a))
    }
    func drawEntityRect(x: Float, y: Float, width: Float, height: Float, color: SIMD4<Float>) {
        drawMorph(x: x + (width / 2.0), y: y + (height / 2.0), width: width, height: height, cornerRadius: 0, color: color)
    }
    
    func drawEntityRoundedRect(x: Float, y: Float, width: Float, height: Float, cornerRadius: Float, r: UInt8, g: UInt8, b: UInt8, a: UInt8) {
        drawMorph(x: x + (width / 2.0), y: y + (height / 2.0), width: width, height: height, cornerRadius: cornerRadius, color: colorFromBytes(r: r, g: g, b: b, a: a))
    }
    func drawEntityRoundedRect(x: Float, y: Float, width: Float, height: Float, cornerRadius: Float, color: SIMD4<Float>) {
        drawMorph(x: x + (width / 2.0), y: y + (height / 2.0), width: width, height: height, cornerRadius: cornerRadius, color: color)
    }
    
    func drawEntityRectLines(x: Float, y: Float, width: Float, height: Float, thickness: Float, r: UInt8, g: UInt8, b: UInt8, a: UInt8) {
        drawMorphLines(x: x + (width / 2.0), y: y + (height / 2.0), width: width, height: height, cornerRadius: 0, thickness: thickness, color: colorFromBytes(r: r, g: g, b: b, a: a))
    }
    func drawEntityRectLines(x: Float, y: Float, width: Float, height: Float, thickness: Float, color: SIMD4<Float>) {
        drawMorphLines(x: x + (width / 2.0), y: y + (height / 2.0), width: width, height: height, cornerRadius: 0, thickness: thickness, color: color)
    }
    
    
    // MARK: - Text Mesh Building (Explicit Caller-Owned Cache)
    func makeTextMesh(for text: String) -> TextMesh {
        var glyphs: [LocalGlyph] = []
        let size = buildLocalGlyphs(for: text, into: &glyphs)
        return TextMesh(text: text, glyphs: glyphs, unscaledSize: size)
    }
    
    func updateTextMesh(_ mesh: inout TextMesh, text: String) {
        guard mesh.text != text else { return }
        mesh.text = text
        mesh.unscaledSize = buildLocalGlyphs(for: text, into: &mesh.glyphs)
    }
    
    // MARK: - Text Drawing (Cached Instanced SIMD Path)
    func drawText(_ mesh: TextMesh,
                  posX: Float, posY: Float,
                  fontSize: Float,
                  color: SIMD4<Float>) {
        guard !mesh.isEmpty else { return }
        
        let count = mesh.glyphs.count
        let startIndex = addToDrawBatchAndGetAdjustedIndex(type: .text, increment: count)
        let origin = SIMD4<Float>(posX, posY, posX, posY)
        let dst = textGlyphInstancesPtr.advanced(by: startIndex)
        
        mesh.glyphs.withUnsafeBufferPointer { src in
            for i in 0..<count {
                let g = src[i]
                dst[i] = GlyphInstanceData(
                    posRect: origin + g.posRect * fontSize,
                    uvRect: g.uvRect,
                    textColor: color
                )
            }
        }
        textGlyphCount += count
    }
    
    // MARK: - Text Drawing (Zero-Allocation Direct Instanced Path)
    func drawText(text: String,
                  posX: Float, posY: Float,
                  fontSize: Float,
                  color: SIMD4<Float>) {
        let maxGlyphs = text.unicodeScalars.count
        guard maxGlyphs > 0 else { return }
        
        let prevBatchType = curDrawBatchType
        let startIndex = addToDrawBatchAndGetAdjustedIndex(type: .text, increment: maxGlyphs)
        let dst = textGlyphInstancesPtr.advanced(by: startIndex)
        
        let actualCount = writeDirectGlyphs(
            for: text,
            posX: posX,
            posY: posY,
            fontSize: fontSize,
            color: color,
            destPtr: dst
        )
        
        // Reclaim unused buffer slots if whitespace/control characters were skipped
        if actualCount < maxGlyphs {
            let unused = maxGlyphs - actualCount
            nextStartIndexForTypePtr[DrawBatchType.text.rawValue] -= unused
            
            if actualCount == 0 && prevBatchType != .text {
                drawBatchCount -= 1
                curDrawBatchType = drawBatchCount > 0 ? drawBatchesPtr[drawBatchCount - 1].type : .none
            } else {
                drawBatchesPtr[drawBatchCount - 1].count -= unused
            }
        }
        
        textGlyphCount += actualCount
    }
    
    private func buildLocalGlyphs(for text: String, into glyphs: inout [LocalGlyph]) -> SIMD2<Float> {
        glyphs.removeAll(keepingCapacity: true)
        guard !text.isEmpty else { return .zero }
        glyphs.reserveCapacity(text.unicodeScalars.count)
        
        let atlasWidth = Float(fontAtlas.atlas.width)
        let atlasHeight = Float(fontAtlas.atlas.height)
        let invEmSize = 1.0 / Float(fontAtlas.metrics.emSize)
        
        let lineHeight = Float(fontAtlas.metrics.lineHeight) * invEmSize
        let ascender = Float(fontAtlas.metrics.ascender) * invEmSize
        
        var cursorX: Float = 0
        var cursorY: Float = -ascender
        var maxXInLine: Float = 0
        var maxLineWidth: Float = 0
        var lineCount = 1
        var previousChar: UInt32 = 0
        
        for char in text.unicodeScalars {
            if char == "\n" {
                maxLineWidth = max(maxLineWidth, maxXInLine)
                cursorX = 0
                maxXInLine = 0
                cursorY -= lineHeight
                lineCount += 1
                previousChar = 0
                continue
            }
            
            let unicode = char.value
            if previousChar != 0 {
                let key = (UInt64(previousChar) << 32) | UInt64(unicode)
                if let kern = fontKerning[key] {
                    cursorX += Float(kern.advance) * invEmSize
                }
            }
            
            guard let glyph = fontGlyphs[unicode] else {
                previousChar = 0
                continue
            }
            
            if let plane = glyph.planeBounds, let atlas = glyph.atlasBounds {
                let x0 = cursorX + Float(plane.left) * invEmSize
                let y0 = cursorY + Float(plane.bottom) * invEmSize
                let x1 = cursorX + Float(plane.right) * invEmSize
                let y1 = cursorY + Float(plane.top) * invEmSize
                
                maxXInLine = max(maxXInLine, x1)
                
                let u0 = Float(atlas.left) / atlasWidth
                let u1 = Float(atlas.right) / atlasWidth
                let v0 = Float(atlasHeight - Float(atlas.top)) / atlasHeight
                let v1 = Float(atlasHeight - Float(atlas.bottom)) / atlasHeight
                
                glyphs.append(LocalGlyph(
                    posRect: SIMD4<Float>(x0, y0, x1, y1),
                    uvRect: SIMD4<Float>(u0, v0, u1, v1)
                ))
            } else {
                maxXInLine = max(maxXInLine, cursorX + Float(glyph.advance) * invEmSize)
            }
            
            cursorX += Float(glyph.advance) * invEmSize
            previousChar = unicode
        }
        
        return SIMD2<Float>(max(maxLineWidth, maxXInLine), Float(lineCount) * lineHeight)
    }
    
    private func writeDirectGlyphs(for text: String,
                                   posX: Float, posY: Float,
                                   fontSize: Float,
                                   color: SIMD4<Float>,
                                   destPtr: UnsafeMutablePointer<GlyphInstanceData>) -> Int {
        let atlasWidth = Float(fontAtlas.atlas.width)
        let atlasHeight = Float(fontAtlas.atlas.height)
        let scale = fontSize / Float(fontAtlas.metrics.emSize)
        let lineHeight = Float(fontAtlas.metrics.lineHeight) * scale
        let ascender = Float(fontAtlas.metrics.ascender) * scale
        
        var cursorX = posX
        var cursorY = posY - ascender
        var previousChar: UInt32 = 0
        var glyphIndex = 0
        
        for char in text.unicodeScalars {
            if char == "\n" {
                cursorX = posX
                cursorY -= lineHeight
                previousChar = 0
                continue
            }
            
            let unicode = char.value
            if previousChar != 0 {
                let key = (UInt64(previousChar) << 32) | UInt64(unicode)
                if let kern = fontKerning[key] {
                    cursorX += Float(kern.advance) * scale
                }
            }
            
            guard let glyph = fontGlyphs[unicode] else {
                previousChar = unicode
                continue
            }
            
            if let plane = glyph.planeBounds, let atlas = glyph.atlasBounds {
                let x0 = cursorX + Float(plane.left) * scale
                let y0 = cursorY + Float(plane.bottom) * scale
                let x1 = cursorX + Float(plane.right) * scale
                let y1 = cursorY + Float(plane.top) * scale
                
                let u0 = Float(atlas.left) / atlasWidth
                let u1 = Float(atlas.right) / atlasWidth
                let v0 = Float(atlasHeight - Float(atlas.top)) / atlasHeight
                let v1 = Float(atlasHeight - Float(atlas.bottom)) / atlasHeight
                
                destPtr[glyphIndex] = GlyphInstanceData(
                    posRect: SIMD4<Float>(x0, y0, x1, y1),
                    uvRect: SIMD4<Float>(u0, v0, u1, v1),
                    textColor: color
                )
                glyphIndex += 1
            }
            
            cursorX += Float(glyph.advance) * scale
            previousChar = unicode
        }
        
        return glyphIndex
    }
}

// MARK: - Math Helpers
extension float4x4 {
    init(tx: Float, ty: Float) {
        self = matrix_identity_float4x4
        columns.3.x = tx
        columns.3.y = ty
    }
    
    init (scaleX: Float, scaleY: Float) {
        self = matrix_identity_float4x4
        columns.0.x = scaleX
        columns.1.y = scaleY
        columns.2.z = 1.0
    }
    
    init (scaleXY: Float) {
        self = matrix_identity_float4x4
        columns.0.x = scaleXY
        columns.1.y = scaleXY
        columns.2.z = 1.0
    }

    init(rotationZ angle: Float) {
        self = matrix_identity_float4x4
        columns.0.x = cos(angle)
        columns.0.y = sin(angle)
        columns.1.x = -sin(angle)
        columns.1.y = cos(angle)
    }
    
    // NOTE: Use this if possible, most efficient!
    init(tx: Float, ty: Float, scaleX: Float, scaleY: Float, rotationZ angle: Float) {
        let c = cos(angle)
        let s = sin(angle)
        
        self = matrix_identity_float4x4
        self.columns.0 = SIMD4<Float>(c * scaleX, s * scaleX, 0, 0)
        self.columns.1 = SIMD4<Float>(-s * scaleY, c * scaleY, 0, 0)
        self.columns.3 = SIMD4<Float>(tx, ty, 0, 1)
    }
    
    static func pixelSpaceProjection(screenWidth: Float, screenHeight: Float) -> float4x4 {
        let scaleX = 2.0 / screenWidth
        let scaleY = 2.0 / screenHeight
        return float4x4(columns: (
            SIMD4<Float>( scaleX,      0, 0, 0),
            SIMD4<Float>(     0,  scaleY, 0, 0),
            SIMD4<Float>(     0,      0, 1, 0),
            SIMD4<Float>(     0,      0, 0, 1)
        ))
    }
}

// MARK: - Text Structs
struct LocalGlyph {
    var posRect: SIMD4<Float> // x0, y0, x1, y1 (normalized by emSize)
    var uvRect: SIMD4<Float>  // u0, v0, u1, v1
}

struct TextMesh {
    fileprivate(set) var text: String
    fileprivate var glyphs: [LocalGlyph]
    fileprivate(set) var unscaledSize: SIMD2<Float>
    
    var isEmpty: Bool { glyphs.isEmpty }
    
    func measureBounds(fontSize: Float) -> (width: Float, height: Float) {
        return (unscaledSize.x * fontSize, unscaledSize.y * fontSize)
    }
}

// MARK: - Font Atlas Structs
struct FontAtlas: Codable {
    let atlas: AtlasMetrics
    let metrics: FontMetrics
    let glyphs: [Glyph]
    let kerning: [Kerning]
}

struct AtlasMetrics: Codable {
    let type: String
    let distanceRange: Float
    let size: Float
    let width: Int
    let height: Int
    let yOrigin: String
}

struct FontMetrics: Codable {
    let emSize: Float
    let lineHeight: Float
    let ascender: Float
    let descender: Float
    let underlineY: Float
    let underlineThickness: Float
}

struct Glyph: Codable {
    let unicode: Int
    let advance: Float
    let planeBounds: Bounds?
    let atlasBounds: Bounds?
}

struct Bounds: Codable {
    let left: Float
    let bottom: Float
    let right: Float
    let top: Float
}

struct Kerning: Codable {
    let unicode1: Int
    let unicode2: Int
    let advance: Float
}
