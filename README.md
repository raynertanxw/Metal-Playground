# An Exploration into Metal
This is an exploratory project where I try my hand out at making an over simplified render engine using Metal.
I started off wanting to create a simple game, where I kept my game logic in simple c. And then I have various platform layers.
I wanted to try my hand at creating a platform layer for both MacOS and iOS where I can simply draw some primitives, some textured quads, and some text, using Metal. Instead of having wrappers around Vulkan or SDL.
Additionally, I wanted everything of this platform layer to be kept in Xcode, so that I could use native frameworks like GameController and GameKit.

In this project there are:
- 2 main shader pipelines (merged down from 3!)
  - Unified Entity "uber-shader" that handles both SDF based primitives (using a universal rounded-box SDF that supports shape morphing) and single sprite atlas textures 
  - MSDF based text (with support for cached `TextMesh` objects so static text doesn't need to be rebuilt every frame) 
- Drawcalls are batched by shader pipeline automatically — since primitives and sprites share the Entity pipeline, you can interleave shapes, lines, and textured quads into a single draw call without breaking batches, 
- Native iOS and native MacOS targets
  - MacOS has swift and CPP targets. Swift one is more to align with iOS to make it easier to port over iOS games with mac. CPP is for much higher power or if you are more used to C / C++ in general.
  - NOTE: c++ only used for the MacOS CPP target (both Swift and CPP targets share the same `.metal` shaders, `ShaderTypes.h`, and resource files)
- Max entity (primitives + textured quads) instance limits and text vertex draw limits. You may choose to modify them according to your target device support.

## What NOT to expect:
- Super clean industry practice commits and code.
- 100% bug free.

## What you can use this for:
- A starting point for pet projects.
- A playground to test out some ideas.
- **Use this as your own code! No need for attribution**, I made it open for all to freely use. Since when trying this out myself, I was frustrated with the lack of resources that dove deeper into this specific use-case.
- I personally have used this as a backbone for a c-interoped game project on iOS. Where my core game logic is imported c files, and my platform layer is this barebones rendering engine + some other stuff that interfaces with GameKit, GameController Framework, etc.

# Future ideas / optimisations
- Have a metal-cpp version for iOS target (currently metal-cpp source from apple is only for AppKit not UIKit)
- Figure out how to properly make swift arrays faster, bypassing all safety checks to match performance of metal-cpp
- Extend TextureAtlas shader pipeline to support multiple textures.

# External Tools used:
## Font to MSDF font files
- Public github tool [https://github.com/Chlumsky/msdf-atlas-gen](https://github.com/Chlumsky/msdf-atlas-gen)
- Refer to [this guide](_EXTERNAL_TOOLS/msdf-atlas-gen/mdsf-atlas-gen-README.md) for how to use the tool (and optionally build it yourself again for mac as author only provides .exe releases)
- The resulting .json, .png, are to be placed into the `Metal Playground Shared/Resources` folder

## Custom Sprite Packer Tool
- A customised texture atlas generator that generates the `.png` and `.txt` texture atlas assets that MetalPlayground uses by default.
- Refer to [this guide](_EXTERNAL_TOOLS/texturepacker/texturepacker-README.md) for how to use the tool.

## Used only for Mac CPP target
### JSON for Modern C++
- Used a JSON library to help with parsing the MSDF font json files.
- Used this github repo [https://github.com/nlohmann/json](https://github.com/nlohmann/json)
- Only used for metal-cpp target, as we don't need this as JSON Codables are built into swift.

### STB_IMAGE
- metal-cpp doesn't have helper funciton to load a texture resource. So had to create a custom loadTexture function.
- So had to use `stb_image.h` from [https://github.com/nothings/stb](https://github.com/nothings/stb) to load the raw bytes from image resources.
- This is to help with all the possible image file formats.
- This is only used for the metal-cpp target, as we don't need this if we have access to Swift's MTKTextureLoader.

