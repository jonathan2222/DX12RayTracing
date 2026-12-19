// Note: The order of the types need to match the order of the type flags!
DEF_SHADER_TYPE(ShaderTypeFlag::Vertex, "Vertex", "VertexMain", "vs", ".vs")
DEF_SHADER_TYPE(ShaderTypeFlag::Pixel, "Pixel", "PixelMain", "ps", ".ps")
DEF_SHADER_TYPE(ShaderTypeFlag::Compute, "Compute", "ComputeMain", "cs", ".cs")
DEF_SHADER_TYPE(ShaderTypeFlag::Geometry, "Geometry", "GeometryMain", "gs", ".gs")
DEF_SHADER_TYPE(ShaderTypeFlag::Domain, "Domain", "DomainMain", "ds", ".ds")
DEF_SHADER_TYPE(ShaderTypeFlag::Hull, "Hull", "HullMain", "hs", ".hs")
