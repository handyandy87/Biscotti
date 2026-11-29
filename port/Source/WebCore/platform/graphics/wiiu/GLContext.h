// The GL context TextureMapper asks for, on the Wii U: there's only the GL layer over GX2
// (GLESWiiU.h), so there's one context and it's always current. It says GLES 2, and has the
// extensions that layer has.

#pragma once

namespace WebCore {

class GLContext {
public:
    static GLContext* current()
    {
        static GLContext context;
        return &context;
    }

    unsigned version() const { return 200; }
    void* platformContext() const { return const_cast<GLContext*>(this); }

    struct GLExtensions {
        bool OES_texture_npot { true };
        bool EXT_unpack_subimage { true };
        bool APPLE_sync { false };
        bool OES_packed_depth_stencil { true };
    };
    const GLExtensions& glExtensions() const { return m_extensions; }

private:
    GLExtensions m_extensions;
};

} // namespace WebCore
