# Environment maps

## studio_small_09_1k.hdr

- Source: Poly Haven, "Studio Small 09" (1k Radiance HDR)
- URL: https://dl.polyhaven.org/file/ph-assets/HDRIs/hdr/1k/studio_small_09_1k.hdr
- License: CC0 1.0 Universal (public domain). Poly Haven releases its HDRIs
  under CC0; no attribution is required, but this file keeps the provenance
  for the render slice.
- Purpose: real image-based-lighting source for the production Shaded pass.
  `Engine::Rendering::IBLBaker` converts the equirectangular HDR into a
  cubemap and bakes the irradiance, prefiltered specular and BRDF LUT maps.
  If this file is missing or the bake fails, the viewport keeps the single
  ambient term instead of faking an environment.
