#include "webgl2_glentrypoints.h"

#include <GLES3/gl3.h>
#include <GLES3/gl2ext.h>
#include <emscripten/html5_webgl.h>
#include <webgl/webgl2.h>

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <string>
#include <unordered_map>
#include <vector>
#include <math.h>

#ifndef GL_UNSIGNED_INT_8_8_8_8
#define GL_UNSIGNED_INT_8_8_8_8 0x8035
#endif
#ifndef GL_BGRA
#define GL_BGRA 0x80E1
#endif
#ifndef GL_BGR
#define GL_BGR 0x80E0
#endif
#ifndef GL_UNSIGNED_INT_8_8_8_8_REV
#define GL_UNSIGNED_INT_8_8_8_8_REV 0x8367
#endif
#ifndef GL_UNSIGNED_SHORT_4_4_4_4_REV
#define GL_UNSIGNED_SHORT_4_4_4_4_REV 0x8365
#endif
#ifndef GL_UNSIGNED_SHORT_1_5_5_5_REV
#define GL_UNSIGNED_SHORT_1_5_5_5_REV 0x8366
#endif
#ifndef GL_RGB5
#define GL_RGB5 0x8050
#endif
#ifndef GL_SRGB_EXT
#define GL_SRGB_EXT 0x8C40
#endif
#ifndef GL_SRGB_ALPHA_EXT
#define GL_SRGB_ALPHA_EXT 0x8C42
#endif
#ifndef GL_LUMINANCE8
#define GL_LUMINANCE8 0x8040
#endif
#ifndef GL_INTENSITY8
#define GL_INTENSITY8 0x804B
#endif
#ifndef GL_ALPHA8
#define GL_ALPHA8 0x803C
#endif
#ifndef GL_LUMINANCE8_ALPHA8
#define GL_LUMINANCE8_ALPHA8 0x8045
#endif
#ifndef GL_COMPRESSED_RGB_S3TC_DXT1_EXT
#define GL_COMPRESSED_RGB_S3TC_DXT1_EXT 0x83F0
#endif
#ifndef GL_COMPRESSED_RGBA_S3TC_DXT1_EXT
#define GL_COMPRESSED_RGBA_S3TC_DXT1_EXT 0x83F1
#endif
#ifndef GL_COMPRESSED_RGBA_S3TC_DXT3_EXT
#define GL_COMPRESSED_RGBA_S3TC_DXT3_EXT 0x83F2
#endif
#ifndef GL_COMPRESSED_RGBA_S3TC_DXT5_EXT
#define GL_COMPRESSED_RGBA_S3TC_DXT5_EXT 0x83F3
#endif
#ifndef GL_COMPRESSED_SRGB_S3TC_DXT1_EXT
#define GL_COMPRESSED_SRGB_S3TC_DXT1_EXT 0x8C4C
#endif
#ifndef GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT
#define GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT 0x8C4D
#endif
#ifndef GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT
#define GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT 0x8C4E
#endif
#ifndef GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT
#define GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT 0x8C4F
#endif
#ifndef GL_TEXTURE_SRGB_DECODE_EXT
#define GL_TEXTURE_SRGB_DECODE_EXT 0x8A48
#endif
#ifndef GL_TEXTURE_BORDER_COLOR
#define GL_TEXTURE_BORDER_COLOR 0x1004
#endif
#ifndef GL_TEXTURE_LOD_BIAS
#define GL_TEXTURE_LOD_BIAS 0x8501
#endif
#ifndef GL_CLAMP_TO_BORDER
#define GL_CLAMP_TO_BORDER 0x812D
#endif
#ifndef GL_SAMPLES_PASSED_ARB
#define GL_SAMPLES_PASSED_ARB 0x8914
#endif
#ifndef GL_ALPHA_TEST
#define GL_ALPHA_TEST 0x0BC0
#endif
#ifndef GL_FRAMEBUFFER_SRGB
#define GL_FRAMEBUFFER_SRGB 0x8DB9
#endif
#ifndef GL_TEXTURE_CUBE_MAP_SEAMLESS
#define GL_TEXTURE_CUBE_MAP_SEAMLESS 0x884F
#endif
#ifndef GL_MULTISAMPLE
#define GL_MULTISAMPLE 0x809D
#endif
#ifndef GL_DEPTH_CLAMP
#define GL_DEPTH_CLAMP 0x864F
#endif
#ifndef GL_FRONT_LEFT
#define GL_FRONT_LEFT 0x0400
#endif
#ifndef GL_BACK_LEFT
#define GL_BACK_LEFT 0x0402
#endif
#ifndef GL_MAP_FLUSH_EXPLICIT_BIT
#define GL_MAP_FLUSH_EXPLICIT_BIT 0x0010
#endif

struct ShadowMapState
{
	bool active = false;
	GLintptr offset = 0;
	GLsizeiptr length = 0;
	bool explicitFlush = false;
	std::vector<uint8_t> data;
};

struct VertexAttribState
{
	bool enabled = false;
	GLuint vbo = 0;
	GLint size = 4;
	GLenum type = GL_FLOAT;
	GLboolean normalized = GL_FALSE;
	GLsizei stride = 0;
	const void *ptr = nullptr;
	bool specified = false;
};

struct VaoState
{
	VertexAttribState attribs[16];
	VertexAttribState applied[16];
};

// chrome's metal backend ends the render pass when a buffer the gpu is using gets modified
// small updates stay pending here and are drawn from buffers of their own
struct PendingUpload
{
	GLintptr offset;
	std::vector<uint8_t> data;
	GLuint buffer;
	GLintptr End() const { return offset + (GLintptr)data.size(); }
};

static std::unordered_map<GLuint, GLsizeiptr> g_BufferSizes;
static std::unordered_map<GLenum, GLuint> g_BoundBuffers;
static std::unordered_map<GLenum, ShadowMapState> g_ShadowMaps;
static std::unordered_map<GLuint, VaoState> g_VaoStates;
static std::unordered_map<GLuint, std::vector<PendingUpload>> g_PendingUploads;
static std::vector<GLuint> g_FreeUploadBuffers[2];
static GLuint g_BoundVao = 0;
static GLuint g_BoundDrawFbo = 0;
static int g_S3tcSrgbSupport = -1; // -1 unknown, 0 no, 1 yes

static bool HasS3tcSrgb()
{
	if ( g_S3tcSrgbSupport < 0 )
	{
		EMSCRIPTEN_WEBGL_CONTEXT_HANDLE ctx = emscripten_webgl_get_current_context();
		g_S3tcSrgbSupport = ( ctx > 0 && emscripten_webgl_enable_extension( ctx, "WEBGL_compressed_texture_s3tc_srgb" ) ) ? 1 : 0;
	}
	return g_S3tcSrgbSupport == 1;
}

static void EnableUsefulWebGL2Extensions()
{
	EMSCRIPTEN_WEBGL_CONTEXT_HANDLE ctx = emscripten_webgl_get_current_context();
	if ( ctx <= 0 )
		return;
	std::string found, missing;
	for ( const char *pszExt : { "WEBGL_compressed_texture_s3tc", "WEBGL_compressed_texture_s3tc_srgb", "EXT_color_buffer_float",
		"EXT_color_buffer_half_float", "OES_texture_float_linear", "EXT_texture_filter_anisotropic" } )
	{
		std::string &list = emscripten_webgl_enable_extension( ctx, pszExt ) ? found : missing;
		list += std::string( " " ) + pszExt;
	}
	printf( "WebGL extensions in use:%s\n", found.c_str() );
	if ( !missing.empty() )
		printf( "WebGL extensions this browser lacks:%s\n", missing.c_str() );
}

static void wgl2_glBindBuffer( GLenum target, GLuint buffer )
{
	g_BoundBuffers[target] = buffer;
	glBindBuffer( target, buffer );
}

static std::vector<GLuint> &FreeUploadBuffers( GLenum target )
{
	return g_FreeUploadBuffers[target == GL_ELEMENT_ARRAY_BUFFER];
}

static void WritePendingUploads( GLenum target, GLuint buffer, size_t count )
{
	auto it = g_PendingUploads.find( buffer );
	if ( it == g_PendingUploads.end() )
		return;
	std::vector<PendingUpload> &uploads = it->second;
	if ( count > uploads.size() )
		count = uploads.size();
	for ( size_t i = 0; i < count; ++i )
	{
		glBufferSubData( target, uploads[i].offset, uploads[i].data.size(), uploads[i].data.data() );
		if ( uploads[i].buffer )
			FreeUploadBuffers( target ).push_back( uploads[i].buffer );
	}
	uploads.erase( uploads.begin(), uploads.begin() + count );
}

static void DropPendingUploads( GLenum target, GLuint buffer )
{
	auto it = g_PendingUploads.find( buffer );
	if ( it == g_PendingUploads.end() )
		return;
	for ( const PendingUpload &upload : it->second )
	{
		if ( upload.buffer )
			FreeUploadBuffers( target ).push_back( upload.buffer );
	}
	it->second.clear();
}

static void wgl2_glBufferSubData( GLenum target, GLintptr offset, GLsizeiptr size, const void *data )
{
	const size_t kMaxPending = 128;
	const GLuint buffer = g_BoundBuffers[target];
	if ( !buffer || size <= 0 || ( target != GL_ARRAY_BUFFER && target != GL_ELEMENT_ARRAY_BUFFER ) )
	{
		glBufferSubData( target, offset, size, data );
		return;
	}
	if ( size > 65536 )
	{
		WritePendingUploads( target, buffer, SIZE_MAX );
		glBufferSubData( target, offset, size, data );
		return;
	}

	std::vector<PendingUpload> &uploads = g_PendingUploads[buffer];
	if ( uploads.size() >= kMaxPending )
		WritePendingUploads( target, buffer, kMaxPending / 2 );
	const uint8_t *bytes = (const uint8_t *)data;
	uploads.push_back( { offset, std::vector<uint8_t>( bytes, bytes + size ), 0 } );
}

static GLuint ResolveUpload( GLenum target, GLuint buffer, GLintptr base, GLintptr begin, GLintptr end, GLintptr &resolvedBase )
{
	resolvedBase = base;
	auto it = g_PendingUploads.find( buffer );
	if ( it == g_PendingUploads.end() )
		return buffer;

	std::vector<PendingUpload> &uploads = it->second;
	for ( size_t i = uploads.size(); i-- > 0; )
	{
		PendingUpload &upload = uploads[i];
		if ( upload.End() <= begin || upload.offset >= end )
			continue;
		if ( upload.offset > begin || upload.End() < end || base < upload.offset || ( ( base - upload.offset ) & ( target == GL_ARRAY_BUFFER ? 3 : 1 ) ) )
		{
			glBindBuffer( target, buffer );
			WritePendingUploads( target, buffer, SIZE_MAX );
			return buffer;
		}
		if ( !upload.buffer )
		{
			std::vector<GLuint> &unused = FreeUploadBuffers( target );
			if ( unused.empty() )
			{
				glGenBuffers( 1, &upload.buffer );
			}
			else
			{
				upload.buffer = unused.back();
				unused.pop_back();
			}
			glBindBuffer( target, upload.buffer );
			glBufferData( target, upload.data.size(), upload.data.data(), GL_STREAM_DRAW );
		}
		resolvedBase = base - upload.offset;
		return upload.buffer;
	}
	return buffer;
}

static void wgl2_glBufferData( GLenum target, GLsizeiptr size, const void *data, GLenum usage )
{
	GLuint buf = g_BoundBuffers[target];
	if ( buf != 0 )
	{
		g_BufferSizes[buf] = size;
		DropPendingUploads( target, buf );
	}
	glBufferData( target, size, data, usage );
}

static void wgl2_glDeleteBuffers( GLsizei n, const GLuint *buffers )
{
	for ( GLsizei i = 0; i < n; ++i )
	{
		g_BufferSizes.erase( buffers[i] );
		auto pending = g_PendingUploads.find( buffers[i] );
		if ( pending != g_PendingUploads.end() )
		{
			for ( const PendingUpload &upload : pending->second )
			{
				if ( upload.buffer )
					glDeleteBuffers( 1, &upload.buffer );
			}
			g_PendingUploads.erase( pending );
		}
		for ( auto &vao : g_VaoStates )
		{
			for ( VertexAttribState &applied : vao.second.applied )
			{
				if ( applied.vbo == buffers[i] )
					applied.specified = false;
			}
		}
		for ( auto &kv : g_BoundBuffers )
		{
			if ( kv.second == buffers[i] )
				kv.second = 0;
		}
	}
	glDeleteBuffers( n, buffers );
}

static void *wgl2_glMapBufferRange( GLenum target, GLintptr offset, GLsizeiptr length, GLbitfield access )
{
	if ( length <= 0 )
		return nullptr;
	ShadowMapState &st = g_ShadowMaps[target];
	st.active = true;
	st.offset = offset;
	st.length = length;
	st.explicitFlush = ( ( access & GL_MAP_FLUSH_EXPLICIT_BIT ) != 0 );
	if ( st.data.size() < (size_t)length )
		st.data.resize( (size_t)length );
	return st.data.data();
}

static void *wgl2_glMapBufferARB( GLenum target, GLenum /*access*/ )
{
	GLuint buf = g_BoundBuffers[target];
	GLsizeiptr size = 0;
	auto it = g_BufferSizes.find( buf );
	if ( it != g_BufferSizes.end() )
		size = it->second;
	if ( size <= 0 )
		size = 4096;
	return wgl2_glMapBufferRange( target, 0, size, 0 );
}

static void wgl2_glFlushMappedBufferRange( GLenum target, GLintptr offset, GLsizeiptr length )
{
	auto it = g_ShadowMaps.find( target );
	if ( it == g_ShadowMaps.end() || !it->second.active || length <= 0 )
		return;
	ShadowMapState &st = it->second;
	if ( offset >= 0 && offset + length <= st.length )
	{
		wgl2_glBufferSubData( target, st.offset + offset, length, st.data.data() + offset );
	}
}

static GLboolean wgl2_glUnmapBuffer( GLenum target )
{
	auto it = g_ShadowMaps.find( target );
	if ( it == g_ShadowMaps.end() || !it->second.active )
		return GL_TRUE;
	ShadowMapState &st = it->second;
	if ( !st.explicitFlush && st.length > 0 )
	{
		wgl2_glBufferSubData( target, st.offset, st.length, st.data.data() );
	}
	st.active = false;
	return GL_TRUE;
}

static void wgl2_glBindVertexArray( GLuint array )
{
	g_BoundVao = array;
	glBindVertexArray( array );
}

static void wgl2_glDeleteVertexArrays( GLsizei n, const GLuint *arrays )
{
	for ( GLsizei i = 0; i < n; ++i )
	{
		g_VaoStates.erase( arrays[i] );
		if ( g_BoundVao == arrays[i] )
			g_BoundVao = 0;
	}
	glDeleteVertexArrays( n, arrays );
}

static void wgl2_glEnableVertexAttribArray( GLuint index )
{
	if ( index < 16 )
		g_VaoStates[g_BoundVao].attribs[index].enabled = true;
	glEnableVertexAttribArray( index );
}

static void wgl2_glDisableVertexAttribArray( GLuint index )
{
	if ( index < 16 )
		g_VaoStates[g_BoundVao].attribs[index].enabled = false;
	glDisableVertexAttribArray( index );
}

static void wgl2_glBindTexture( GLenum target, GLuint texture )
{
	// togl also unbinds 1D textures, WebGL has none
	if ( target != 0x0DE0 )
		glBindTexture( target, texture );
}

static void wgl2_glVertexAttribPointer( GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void *pointer )
{
	if ( index < 16 )
	{
		VertexAttribState &a = g_VaoStates[g_BoundVao].attribs[index];
		a.vbo = g_BoundBuffers[GL_ARRAY_BUFFER];
		a.size = size;
		a.type = type;
		a.normalized = normalized;
		a.stride = stride;
		a.ptr = pointer;
		a.specified = true;
	}
}

static GLsizei ComputeTightStride( GLint size, GLenum type )
{
	GLsizei compBytes = 4;
	switch ( type )
	{
	case GL_BYTE:
	case GL_UNSIGNED_BYTE: compBytes = 1; break;
	case GL_SHORT:
	case GL_UNSIGNED_SHORT:
	case GL_HALF_FLOAT: compBytes = 2; break;
	default: compBytes = 4; break;
	}
	return size * compBytes;
}

static void ApplyVertexAttribs( GLuint start, GLuint end, GLint baseVertex )
{
	VaoState &vao = g_VaoStates[g_BoundVao];
	bool rebind = false;
	for ( GLuint i = 0; i < 16; ++i )
	{
		VertexAttribState want = vao.attribs[i];
		if ( !want.enabled || !want.specified )
			continue;
		const GLsizei elementSize = ComputeTightStride( want.size, want.type );
		const GLsizei stride = want.stride ? want.stride : elementSize;
		GLintptr base = (GLintptr)want.ptr + (GLintptr)baseVertex * stride;
		if ( want.vbo )
		{
			const GLintptr begin = base + (GLintptr)start * stride;
			const GLuint source = ResolveUpload( GL_ARRAY_BUFFER, want.vbo, base, begin, base + (GLintptr)end * stride + elementSize, base );
			rebind |= source != want.vbo;
			want.vbo = source;
		}
		want.ptr = (const void *)base;

		VertexAttribState &have = vao.applied[i];
		if ( have.specified && have.vbo == want.vbo && have.ptr == want.ptr && have.stride == want.stride &&
			have.size == want.size && have.type == want.type && have.normalized == want.normalized )
			continue;
		glBindBuffer( GL_ARRAY_BUFFER, want.vbo );
		glVertexAttribPointer( i, want.size, want.type, want.normalized, want.stride, want.ptr );
		have = want;
		rebind = true;
	}
	if ( rebind )
		glBindBuffer( GL_ARRAY_BUFFER, g_BoundBuffers[GL_ARRAY_BUFFER] );
}

static void wgl2_glDrawRangeElementsBaseVertex( GLenum mode, GLuint start, GLuint end, GLsizei count, GLenum type, const void *indices, GLint baseVertex )
{
	ApplyVertexAttribs( start, end, baseVertex );

	const GLuint indexBuffer = g_BoundBuffers[GL_ELEMENT_ARRAY_BUFFER];
	if ( !indexBuffer )
	{
		glDrawRangeElements( mode, start, end, count, type, indices );
		return;
	}
	const GLintptr begin = (GLintptr)indices;
	const GLsizei indexSize = type == GL_UNSIGNED_INT ? 4 : type == GL_UNSIGNED_SHORT ? 2 : 1;
	GLintptr offset;
	const GLuint source = ResolveUpload( GL_ELEMENT_ARRAY_BUFFER, indexBuffer, begin, begin, begin + (GLintptr)count * indexSize, offset );
	glBindBuffer( GL_ELEMENT_ARRAY_BUFFER, source );
	glDrawRangeElements( mode, start, end, count, type, (const void *)offset );
	if ( source != indexBuffer )
		glBindBuffer( GL_ELEMENT_ARRAY_BUFFER, indexBuffer );
}

static void wgl2_glDrawRangeElements( GLenum mode, GLuint start, GLuint end, GLsizei count, GLenum type, const void *indices )
{
	wgl2_glDrawRangeElementsBaseVertex( mode, start, end, count, type, indices, 0 );
}

static void wgl2_glDrawArrays( GLenum mode, GLint first, GLsizei count )
{
	if ( count <= 0 )
		return;
	ApplyVertexAttribs( first, first + count - 1, 0 );
	glDrawArrays( mode, first, count );
}

static void wgl2_glShaderSource( GLuint shader, GLsizei count, const GLchar *const *string, const GLint *length )
{
	if ( count == 1 && string && string[0] )
	{
		const char *src = string[0];
		GLint len = ( length && length[0] >= 0 ) ? length[0] : (GLint)strlen( src );
		// GLSL ES 3.00 requires #version 300 es on line 1 (strip leading //GLSLvp or //GLSLfp marker line)
		const char *ver = strstr( src, "#version 300 es" );
		if ( ver && ver > src && ( ver - src ) < 64 )
		{
			GLint skip = (GLint)( ver - src );
			src += skip;
			len -= skip;
		}
		glShaderSource( shader, 1, &src, &len );
		return;
	}
	glShaderSource( shader, count, string, length );
}

static void PrintShaderFailure( GLuint shader )
{
	GLint ok = 0;
	glGetShaderiv( shader, GL_COMPILE_STATUS, &ok );
	if ( ok )
		return;
	char log[4096] = {};
	glGetShaderInfoLog( shader, sizeof( log ) - 1, nullptr, log );
	GLint srcLen = 0;
	glGetShaderiv( shader, GL_SHADER_SOURCE_LENGTH, &srcLen );
	std::vector<char> src( srcLen > 0 ? srcLen + 1 : 1, 0 );
	if ( srcLen > 0 )
		glGetShaderSource( shader, srcLen, nullptr, src.data() );
	fprintf( stderr, "[webgl2] SHADER COMPILE FAILED (id=%u):\n%s\n--- SOURCE ---\n%.1200s\n", shader, log, src.data() );
}

static void wgl2_glLinkProgram( GLuint program )
{
	glLinkProgram( program );
}

static void PrintLinkFailure( GLuint program )
{
	GLuint shaders[2];
	GLsizei count = 0;
	glGetAttachedShaders( program, 2, &count, shaders );
	for ( GLsizei i = 0; i < count; ++i )
		PrintShaderFailure( shaders[i] );
	char log[4096] = {};
	glGetProgramInfoLog( program, sizeof( log ) - 1, nullptr, log );
	fprintf( stderr, "[webgl2] PROGRAM LINK FAILED (id=%u):\n%s\n", program, log );
	fflush( stderr );
}

static void wgl2_glDeleteObjectARB( GLuint obj )
{
	if ( !obj )
		return;
	if ( glIsProgram( obj ) )
		glDeleteProgram( obj );
	else if ( glIsShader( obj ) )
		glDeleteShader( obj );
}

static void wgl2_glGetObjectParameterivARB( GLuint obj, GLenum pname, GLint *params )
{
	// asking waits for the compile, failures are printed when a program using the shader does not link
	if ( glIsProgram( obj ) )
	{
		glGetProgramiv( obj, pname, params );
		if ( pname == GL_LINK_STATUS && !*params )
			PrintLinkFailure( obj );
	}
	else
		*params = ( pname == GL_COMPILE_STATUS ) ? GL_TRUE : 0;
}

static void wgl2_glGetInfoLogARB( GLuint obj, GLsizei maxLength, GLsizei *length, GLchar *infoLog )
{
	if ( glIsProgram( obj ) )
		glGetProgramInfoLog( obj, maxLength, length, infoLog );
	else
		glGetShaderInfoLog( obj, maxLength, length, infoLog );
}

static GLint MapInternalFormat( GLint internalformat )
{
	switch ( internalformat )
	{
	case GL_RGB5: return GL_RGB565;
	case GL_SRGB_EXT: return GL_SRGB8;
	case GL_SRGB_ALPHA_EXT: return GL_SRGB8_ALPHA8;
	case GL_LUMINANCE8:
	case GL_INTENSITY8:
	case GL_LUMINANCE: return GL_R8;
	case GL_ALPHA8: return GL_RGBA8;
	case GL_LUMINANCE8_ALPHA8:
	case GL_LUMINANCE_ALPHA: return GL_RG8;
	case GL_RGB: return GL_RGB8;
	case GL_RGBA: return GL_RGBA8;
	// firefox does not filter 16 bit integer textures, which leaves lightmaps black
	case GL_RGBA16_EXT: return GL_RGBA16F;
	default: return internalformat;
	}
}

static const uint16_t *HalfFromUnorm16()
{
	static const std::vector<uint16_t> s_Table = []
	{
		std::vector<uint16_t> table( 65536 );
		for ( int i = 1; i < 65536; ++i )
		{
			const float value = i / 65535.0f;
			const int exponent = ilogbf( value );
			table[i] = exponent < -14 ? lrintf( ldexpf( value, 24 ) )
				: ( ( exponent + 15 ) << 10 ) + lrintf( ( ldexpf( value, -exponent ) - 1.0f ) * 1024.0f );
		}
		return table;
	}();
	return s_Table.data();
}

static void PreparePixelUpload( GLint &internalformat, GLenum &format, GLenum &type,
	GLsizei width, GLsizei height, GLsizei depth, const void *srcData,
	std::vector<uint8_t> &scratch, const void *&outData )
{
	internalformat = MapInternalFormat( internalformat );
	outData = srcData;
	if ( format == GL_BGRA && internalformat == GL_RGB8 )
		internalformat = GL_RGBA8;
	else if ( format == GL_BGRA && internalformat == GL_SRGB8 )
		internalformat = GL_SRGB8_ALPHA8;

	if ( !srcData )
	{
		if ( internalformat == GL_DEPTH24_STENCIL8 )
		{
			format = GL_DEPTH_STENCIL;
			type = GL_UNSIGNED_INT_24_8;
			return;
		}
		if ( internalformat == GL_DEPTH_COMPONENT24 || internalformat == GL_DEPTH_COMPONENT16 || internalformat == GL_DEPTH_COMPONENT32F )
		{
			format = GL_DEPTH_COMPONENT;
			type = ( internalformat == GL_DEPTH_COMPONENT32F ) ? GL_FLOAT : GL_UNSIGNED_INT;
			return;
		}
		if ( internalformat == GL_RGBA16F || internalformat == GL_RGBA32F )
		{
			format = GL_RGBA;
			type = GL_FLOAT;
			return;
		}
		if ( internalformat == GL_RG16F || internalformat == GL_RG32F )
		{
			format = GL_RG;
			type = GL_FLOAT;
			return;
		}
		if ( internalformat == GL_R16F || internalformat == GL_R32F )
		{
			format = GL_RED;
			type = GL_FLOAT;
			return;
		}
	}

	size_t pixels = (size_t)width * (size_t)height * (size_t)depth;

	if ( format == GL_RGBA && type == GL_UNSIGNED_SHORT )
	{
		type = GL_HALF_FLOAT;
		if ( srcData && pixels > 0 )
		{
			scratch.resize( pixels * 4 * sizeof( uint16_t ) );
			const uint16_t *pHalf = HalfFromUnorm16();
			const uint16_t *s = (const uint16_t *)srcData;
			uint16_t *d = (uint16_t *)scratch.data();
			for ( size_t i = 0; i < pixels * 4; ++i )
				d[i] = pHalf[s[i]];
			outData = scratch.data();
		}
		return;
	}

	if ( format == GL_BGRA )
	{
		// CGLMTex marks formats without alpha with the non reversed type
		const bool bOpaque = type == GL_UNSIGNED_INT_8_8_8_8;
		if ( bOpaque || type == GL_UNSIGNED_INT_8_8_8_8_REV || type == GL_UNSIGNED_BYTE )
		{
			format = GL_RGBA;
			type = GL_UNSIGNED_BYTE;
			if ( srcData && pixels > 0 )
			{
				scratch.resize( pixels * 4 );
				const uint8_t *s = (const uint8_t *)srcData;
				uint8_t *d = scratch.data();
				for ( size_t i = 0; i < pixels; ++i )
				{
					d[0] = s[2];
					d[1] = s[1];
					d[2] = s[0];
					d[3] = bOpaque ? 255 : s[3];
					s += 4;
					d += 4;
				}
				outData = scratch.data();
			}
			return;
		}
		if ( type == GL_UNSIGNED_SHORT_4_4_4_4_REV )
		{
			internalformat = GL_RGBA8;
			format = GL_RGBA;
			type = GL_UNSIGNED_BYTE;
			if ( srcData && pixels > 0 )
			{
				scratch.resize( pixels * 4 );
				const uint16_t *s = (const uint16_t *)srcData;
				uint8_t *d = scratch.data();
				for ( size_t i = 0; i < pixels; ++i )
				{
					uint16_t p = s[i];
					d[0] = (uint8_t)( ( ( p >> 8 ) & 0xF ) * 17 );
					d[1] = (uint8_t)( ( ( p >> 4 ) & 0xF ) * 17 );
					d[2] = (uint8_t)( ( p & 0xF ) * 17 );
					d[3] = (uint8_t)( ( ( p >> 12 ) & 0xF ) * 17 );
					d += 4;
				}
				outData = scratch.data();
			}
			return;
		}
		if ( type == GL_UNSIGNED_SHORT_1_5_5_5_REV )
		{
			internalformat = GL_RGBA8;
			format = GL_RGBA;
			type = GL_UNSIGNED_BYTE;
			if ( srcData && pixels > 0 )
			{
				scratch.resize( pixels * 4 );
				const uint16_t *s = (const uint16_t *)srcData;
				uint8_t *d = scratch.data();
				for ( size_t i = 0; i < pixels; ++i )
				{
					uint16_t p = s[i];
					d[0] = (uint8_t)( ( ( p >> 10 ) & 0x1F ) * 255 / 31 );
					d[1] = (uint8_t)( ( ( p >> 5 ) & 0x1F ) * 255 / 31 );
					d[2] = (uint8_t)( ( p & 0x1F ) * 255 / 31 );
					d[3] = ( p & 0x8000 ) ? 255 : 0;
					d += 4;
				}
				outData = scratch.data();
			}
			return;
		}
		format = GL_RGBA;
	}
	else if ( format == GL_BGR )
	{
		format = GL_RGB;
		if ( srcData && pixels > 0 )
		{
			scratch.resize( pixels * 3 );
			const uint8_t *s = (const uint8_t *)srcData;
			uint8_t *d = scratch.data();
			for ( size_t i = 0; i < pixels; ++i )
			{
				d[0] = s[2];
				d[1] = s[1];
				d[2] = s[0];
				s += 3;
				d += 3;
			}
			outData = scratch.data();
		}
		return;
	}
	else if ( format == GL_LUMINANCE )
	{
		format = GL_RED;
	}
	else if ( format == GL_LUMINANCE_ALPHA )
	{
		format = GL_RG;
	}
	else if ( format == GL_ALPHA && internalformat == GL_RGBA8 )
	{
		format = GL_RGBA;
		if ( srcData && pixels > 0 )
		{
			scratch.resize( pixels * 4 );
			const uint8_t *s = (const uint8_t *)srcData;
			uint8_t *d = scratch.data();
			for ( size_t i = 0; i < pixels; ++i )
			{
				d[0] = 255; d[1] = 255; d[2] = 255; d[3] = s[i];
				d += 4;
			}
			outData = scratch.data();
		}
	}

	if ( type == GL_UNSIGNED_INT_8_8_8_8_REV )
		type = GL_UNSIGNED_BYTE;
	if ( internalformat == GL_RGB8 && format == GL_RGBA )
		internalformat = GL_RGBA8;
	if ( internalformat == GL_SRGB8 && format == GL_RGBA )
		internalformat = GL_SRGB8_ALPHA8;
}

static void wgl2_glTexImage2D( GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const void *data )
{
	std::vector<uint8_t> scratch;
	const void *uploadData = data;
	PreparePixelUpload( internalformat, format, type, width, height, 1, data, scratch, uploadData );
	glTexImage2D( target, level, internalformat, width, height, 0, format, type, uploadData );
}

// chrome answers color mask queries with a blocking round trip to the gpu process
static GLboolean g_ColorMask[4] = { GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE };

static void wgl2_glColorMask( GLboolean r, GLboolean g, GLboolean b, GLboolean a )
{
	g_ColorMask[0] = r;
	g_ColorMask[1] = g;
	g_ColorMask[2] = b;
	g_ColorMask[3] = a;
	glColorMask( r, g, b, a );
}

static GLint g_UnpackRowLength, g_UnpackSkipPixels, g_UnpackSkipRows;

static void wgl2_glPixelStorei( GLenum pname, GLint param )
{
	switch ( pname )
	{
	case GL_UNPACK_ROW_LENGTH: g_UnpackRowLength = param; return;
	case GL_UNPACK_SKIP_PIXELS: g_UnpackSkipPixels = param; return;
	case GL_UNPACK_SKIP_ROWS: g_UnpackSkipRows = param; return;
	}
	glPixelStorei( pname, param );
}

static size_t SourcePixelSize( GLenum format, GLenum type )
{
	switch ( type )
	{
	case GL_UNSIGNED_SHORT_5_6_5:
	case GL_UNSIGNED_SHORT_4_4_4_4:
	case GL_UNSIGNED_SHORT_5_5_5_1:
	case GL_UNSIGNED_SHORT_4_4_4_4_REV:
	case GL_UNSIGNED_SHORT_1_5_5_5_REV:
		return 2;
	case GL_UNSIGNED_INT_8_8_8_8:
	case GL_UNSIGNED_INT_8_8_8_8_REV:
	case GL_UNSIGNED_INT_2_10_10_10_REV:
		return 4;
	}

	size_t channels = 4;
	switch ( format )
	{
	case GL_RED: case GL_LUMINANCE: case GL_ALPHA: case GL_DEPTH_COMPONENT: channels = 1; break;
	case GL_RG: case GL_LUMINANCE_ALPHA: channels = 2; break;
	case GL_RGB: case GL_BGR: channels = 3; break;
	}
	switch ( type )
	{
	case GL_SHORT: case GL_UNSIGNED_SHORT: case GL_HALF_FLOAT: return channels * 2;
	case GL_INT: case GL_UNSIGNED_INT: case GL_FLOAT: return channels * 4;
	}
	return channels;
}

static void wgl2_glTexSubImage2D( GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLenum type, const void *data )
{
	std::vector<uint8_t> packed;
	if ( data && ( g_UnpackRowLength || g_UnpackSkipPixels || g_UnpackSkipRows ) )
	{
		const size_t pixelSize = SourcePixelSize( format, type );
		const size_t stride = ( g_UnpackRowLength ? g_UnpackRowLength : width ) * pixelSize;
		const size_t rowSize = width * pixelSize;
		const uint8_t *src = (const uint8_t *)data + g_UnpackSkipRows * stride + g_UnpackSkipPixels * pixelSize;
		packed.resize( rowSize * height );
		for ( GLsizei y = 0; y < height; ++y )
			memcpy( packed.data() + y * rowSize, src + y * stride, rowSize );
		data = packed.data();
	}

	std::vector<uint8_t> scratch;
	const void *uploadData = data;
	GLint dummyInternal = GL_RGBA8;
	PreparePixelUpload( dummyInternal, format, type, width, height, 1, data, scratch, uploadData );
	glTexSubImage2D( target, level, xoffset, yoffset, width, height, format, type, uploadData );
}

static void wgl2_glTexImage3D( GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLsizei depth, GLint border, GLenum format, GLenum type, const void *data )
{
	std::vector<uint8_t> scratch;
	const void *uploadData = data;
	PreparePixelUpload( internalformat, format, type, width, height, depth, data, scratch, uploadData );
	glTexImage3D( target, level, internalformat, width, height, depth, 0, format, type, uploadData );
}

static GLenum MapCompressedFormat( GLenum fmt )
{
	if ( !HasS3tcSrgb() )
	{
		switch ( fmt )
		{
		case GL_COMPRESSED_SRGB_S3TC_DXT1_EXT: return GL_COMPRESSED_RGB_S3TC_DXT1_EXT;
		case GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT: return GL_COMPRESSED_RGBA_S3TC_DXT1_EXT;
		case GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT: return GL_COMPRESSED_RGBA_S3TC_DXT3_EXT;
		case GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT: return GL_COMPRESSED_RGBA_S3TC_DXT5_EXT;
		default: break;
		}
	}
	return fmt;
}

static void wgl2_glCompressedTexImage2D( GLenum target, GLint level, GLenum internalformat, GLsizei width, GLsizei height, GLint border, GLsizei imageSize, const void *data )
{
	glCompressedTexImage2D( target, level, MapCompressedFormat( internalformat ), width, height, 0, imageSize, data );
}

static void wgl2_glCompressedTexImage3D( GLenum target, GLint level, GLenum internalformat, GLsizei width, GLsizei height, GLsizei depth, GLint border, GLsizei imageSize, const void *data )
{
	glCompressedTexImage3D( target, level, MapCompressedFormat( internalformat ), width, height, depth, 0, imageSize, data );
}

static bool IsDesktopOnlyCap( GLenum cap )
{
	switch ( cap )
	{
	case GL_ALPHA_TEST:
	case GL_FRAMEBUFFER_SRGB:
	case GL_TEXTURE_CUBE_MAP_SEAMLESS:
	case GL_MULTISAMPLE:
	case GL_DEPTH_CLAMP:
	case GL_TEXTURE_2D:
	case GL_TEXTURE_3D:
	case GL_TEXTURE_CUBE_MAP:
	case 0x3000: // GL_CLIP_PLANE0
	case 0x3001:
	case 0x3002:
	case 0x3003:
	case 0x3004:
	case 0x3005:
	case 0x8620: // GL_VERTEX_PROGRAM_ARB
	case 0x8804: // GL_FRAGMENT_PROGRAM_ARB
		return true;
	default:
		return false;
	}
}

static void wgl2_glEnable( GLenum cap )
{
	if ( IsDesktopOnlyCap( cap ) )
		return;
	glEnable( cap );
}

static void wgl2_glDisable( GLenum cap )
{
	if ( IsDesktopOnlyCap( cap ) )
		return;
	glDisable( cap );
}

static GLboolean wgl2_glIsEnabled( GLenum cap )
{
	if ( IsDesktopOnlyCap( cap ) )
		return GL_FALSE;
	return glIsEnabled( cap );
}

static void wgl2_glTexParameteri( GLenum target, GLenum pname, GLint param )
{
	if ( pname == GL_TEXTURE_SRGB_DECODE_EXT || pname == GL_TEXTURE_LOD_BIAS )
		return;
	if ( ( pname == GL_TEXTURE_WRAP_S || pname == GL_TEXTURE_WRAP_T || pname == GL_TEXTURE_WRAP_R ) && param == GL_CLAMP_TO_BORDER )
		param = GL_CLAMP_TO_EDGE;
	glTexParameteri( target, pname, param );
}

static void wgl2_glTexParameterfv( GLenum target, GLenum pname, const GLfloat *params )
{
	if ( pname == GL_TEXTURE_BORDER_COLOR || pname == GL_TEXTURE_LOD_BIAS )
		return;
	glTexParameterfv( target, pname, params );
}

static void wgl2_glSamplerParameteri( GLuint sampler, GLenum pname, GLint param )
{
	if ( pname == GL_TEXTURE_SRGB_DECODE_EXT || pname == GL_TEXTURE_LOD_BIAS )
		return;
	if ( ( pname == GL_TEXTURE_WRAP_S || pname == GL_TEXTURE_WRAP_T || pname == GL_TEXTURE_WRAP_R ) && param == GL_CLAMP_TO_BORDER )
		param = GL_CLAMP_TO_EDGE;
	glSamplerParameteri( sampler, pname, param );
}

static void wgl2_glSamplerParameterf( GLuint sampler, GLenum pname, GLfloat param )
{
	if ( pname == GL_TEXTURE_LOD_BIAS )
		return;
	glSamplerParameterf( sampler, pname, param );
}

static void wgl2_glSamplerParameterfv( GLuint sampler, GLenum pname, const GLfloat *params )
{
	if ( pname == GL_TEXTURE_BORDER_COLOR || pname == GL_TEXTURE_LOD_BIAS )
		return;
	glSamplerParameterfv( sampler, pname, params );
}

static void wgl2_glClearDepth( double d )
{
	glClearDepthf( (GLfloat)d );
}

static void wgl2_glDepthRange( double n, double f )
{
	glDepthRangef( (GLfloat)n, (GLfloat)f );
}

static void wgl2_glGetDoublev( GLenum pname, double *params )
{
	GLfloat tmp[16] = {};
	glGetFloatv( pname, tmp );
	if ( params )
		params[0] = (double)tmp[0];
}

static GLuint g_BlitProg = 0;
static GLuint g_BlitVao = 0;
static GLint g_BlitFlipLoc = -1;
static GLint g_BlitEncodeLoc = -1;

static void EnsureBlitPipeline()
{
	if ( g_BlitProg ) return;
	const char *vsSrc =
		"#version 300 es\n"
		"precision highp float;\n"
		"uniform float uFlipY;\n"
		"out vec2 vUV;\n"
		"void main(){\n"
		"  vec2 p = vec2((gl_VertexID == 1) ? 3.0 : -1.0, (gl_VertexID == 2) ? 3.0 : -1.0);\n"
		"  gl_Position = vec4(p, 0.0, 1.0);\n"
		"  vec2 uv = p * 0.5 + 0.5;\n"
		"  vUV = vec2(uv.x, (uFlipY > 0.5) ? (1.0 - uv.y) : uv.y);\n"
		"}\n";
	const char *fsSrc =
		"#version 300 es\n"
		"precision highp float;\n"
		"uniform sampler2D uTex;\n"
		"in vec2 vUV;\n"
		"layout(location = 0) out vec4 oColor;\n"
		"uniform bool uEncode;\n"
		"void main(){\n"
		"  vec3 c = texture(uTex, vUV).rgb;\n"
		"  if (uEncode) c = mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, vec3(greaterThan(c, vec3(0.0031308))));\n"
		"  oColor = vec4(c, 1.0);\n"
		"}\n";
	GLuint vs = glCreateShader( GL_VERTEX_SHADER );
	glShaderSource( vs, 1, &vsSrc, nullptr );
	glCompileShader( vs );
	GLuint fs = glCreateShader( GL_FRAGMENT_SHADER );
	glShaderSource( fs, 1, &fsSrc, nullptr );
	glCompileShader( fs );
	g_BlitProg = glCreateProgram();
	glAttachShader( g_BlitProg, vs );
	glAttachShader( g_BlitProg, fs );
	glLinkProgram( g_BlitProg );
	glDeleteShader( vs );
	glDeleteShader( fs );
	glUseProgram( g_BlitProg );
	glUniform1i( glGetUniformLocation( g_BlitProg, "uTex" ), 0 );
	g_BlitFlipLoc = glGetUniformLocation( g_BlitProg, "uFlipY" );
	g_BlitEncodeLoc = glGetUniformLocation( g_BlitProg, "uEncode" );
	glGenVertexArrays( 1, &g_BlitVao );
}

static bool IsSRGBTexture( GLuint texName )
{
	// asking webgl for the encoding stalls on the gpu process, so remember it
	static std::unordered_map<GLuint, bool> s_Known;
	auto known = s_Known.find( texName );
	if ( known != s_Known.end() )
		return known->second;

	static GLuint s_Fbo = 0;
	GLint prevRead = 0, encoding = GL_LINEAR;
	glGetIntegerv( GL_READ_FRAMEBUFFER_BINDING, &prevRead );
	if ( !s_Fbo )
		glGenFramebuffers( 1, &s_Fbo );
	glBindFramebuffer( GL_READ_FRAMEBUFFER, s_Fbo );
	glFramebufferTexture2D( GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texName, 0 );
	glGetFramebufferAttachmentParameteriv( GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_FRAMEBUFFER_ATTACHMENT_COLOR_ENCODING, &encoding );
	glBindFramebuffer( GL_READ_FRAMEBUFFER, prevRead );
	return s_Known[texName] = ( encoding == GL_SRGB );
}

static void DrawFrameCopy( GLuint texName, GLint x, GLint y, GLint w, GLint h, bool bFlip )
{
	GLint prevProg = 0, prevVao = 0, prevActiveTex = 0, prevTex0 = 0, prevSampler0 = 0;
	GLint prevVp[4] = {};
	GLboolean prevDepth = glIsEnabled( GL_DEPTH_TEST );
	GLboolean prevBlend = glIsEnabled( GL_BLEND );
	GLboolean prevCull = glIsEnabled( GL_CULL_FACE );
	GLboolean prevScissor = glIsEnabled( GL_SCISSOR_TEST );
	glGetIntegerv( GL_CURRENT_PROGRAM, &prevProg );
	glGetIntegerv( GL_VERTEX_ARRAY_BINDING, &prevVao );
	glGetIntegerv( GL_ACTIVE_TEXTURE, &prevActiveTex );
	glGetIntegerv( GL_VIEWPORT, prevVp );
	glActiveTexture( GL_TEXTURE0 );
	glGetIntegerv( GL_TEXTURE_BINDING_2D, &prevTex0 );
	glGetIntegerv( GL_SAMPLER_BINDING, &prevSampler0 );

	EnsureBlitPipeline();
	glDisable( GL_DEPTH_TEST );
	glDisable( GL_BLEND );
	glDisable( GL_CULL_FACE );
	glDisable( GL_SCISSOR_TEST );
	glColorMask( GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE );

	glViewport( x, y, w, h );
	glUseProgram( g_BlitProg );
	glUniform1f( g_BlitFlipLoc, bFlip ? 1.0f : 0.0f );
	glUniform1i( g_BlitEncodeLoc, IsSRGBTexture( texName ) );
	glBindTexture( GL_TEXTURE_2D, texName );
	glBindSampler( 0, 0 );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR );
	glBindVertexArray( g_BlitVao );
	glDrawArrays( GL_TRIANGLES, 0, 3 );

	glColorMask( g_ColorMask[0], g_ColorMask[1], g_ColorMask[2], g_ColorMask[3] );
	glBindVertexArray( (GLuint)prevVao );
	glBindSampler( 0, (GLuint)prevSampler0 );
	glBindTexture( GL_TEXTURE_2D, (GLuint)prevTex0 );
	glActiveTexture( (GLenum)prevActiveTex );
	glUseProgram( (GLuint)prevProg );
	glViewport( prevVp[0], prevVp[1], prevVp[2], prevVp[3] );
	if ( prevDepth ) glEnable( GL_DEPTH_TEST );
	if ( prevBlend ) glEnable( GL_BLEND );
	if ( prevCull ) glEnable( GL_CULL_FACE );
	if ( prevScissor ) glEnable( GL_SCISSOR_TEST );
}

static GLuint g_LastFrameCopyTex = 0;

static void wgl2_glBlitFramebuffer( GLint sx0, GLint sy0, GLint sx1, GLint sy1, GLint dx0, GLint dy0, GLint dx1, GLint dy1, GLbitfield mask, GLenum filter )
{
	if ( g_BoundDrawFbo != 0 || !( mask & GL_COLOR_BUFFER_BIT ) )
	{
		if ( ( mask & GL_COLOR_BUFFER_BIT ) && abs( dx1 - dx0 ) >= 640 )
		{
			GLint copyTex = 0;
			glGetFramebufferAttachmentParameteriv( GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, &copyTex );
			g_LastFrameCopyTex = (GLuint)copyTex;
		}
		glBlitFramebuffer( sx0, sy0, sx1, sy1, dx0, dy0, dx1, dy1, mask, filter );
		return;
	}
	{
		// a real blit to the canvas would show srgb buffers as linear light
		GLint texName = 0;
		glGetFramebufferAttachmentParameteriv( GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, &texName );
		if ( texName > 0 )
		{
			DrawFrameCopy( (GLuint)texName, ( dx0 < dx1 ) ? dx0 : dx1, ( dy0 < dy1 ) ? dy0 : dy1, abs( dx1 - dx0 ), abs( dy1 - dy0 ), dy0 > dy1 );
		}
	}
}

// webgl occlusion queries have no pixel counts, so auto exposure reads back a tiny copy of the frame instead
// returns gamma space rgba pixels when an earlier request has finished, without ever waiting on the gpu
const uint8_t *WasmGL_PollFrameSample( int *pPixelCount )
{
	enum { W = 64, H = 36 };
	static GLuint s_Tex, s_Fbo, s_Pbo;
	static GLsync s_Fence;
	static uint8_t s_Pixels[W * H * 4];
	*pPixelCount = W * H;

	GLint prevRead, prevDraw, prevPack;
	glGetIntegerv( GL_READ_FRAMEBUFFER_BINDING, &prevRead );
	glGetIntegerv( GL_DRAW_FRAMEBUFFER_BINDING, &prevDraw );
	glGetIntegerv( GL_PIXEL_PACK_BUFFER_BINDING, &prevPack );

	const uint8_t *pResult = nullptr;
	if ( s_Fence )
	{
		GLenum status = glClientWaitSync( s_Fence, 0, 0 );
		if ( status == GL_TIMEOUT_EXPIRED )
			return nullptr;
		glDeleteSync( s_Fence );
		s_Fence = 0;
		glBindBuffer( GL_PIXEL_PACK_BUFFER, s_Pbo );
		emscripten_glGetBufferSubData( GL_PIXEL_PACK_BUFFER, 0, sizeof( s_Pixels ), s_Pixels );
		// chromium 159 warns on every reuse without this, 161 does not
		glBufferData( GL_PIXEL_PACK_BUFFER, sizeof( s_Pixels ), nullptr, GL_STREAM_READ );
		pResult = s_Pixels;
	}

	if ( g_LastFrameCopyTex )
	{
		if ( !s_Tex )
		{
			GLint prevTex;
			glGetIntegerv( GL_TEXTURE_BINDING_2D, &prevTex );
			glGenTextures( 1, &s_Tex );
			glBindTexture( GL_TEXTURE_2D, s_Tex );
			glTexStorage2D( GL_TEXTURE_2D, 1, GL_RGBA8, W, H );
			glBindTexture( GL_TEXTURE_2D, prevTex );
			glGenFramebuffers( 1, &s_Fbo );
			glBindFramebuffer( GL_FRAMEBUFFER, s_Fbo );
			glFramebufferTexture2D( GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_Tex, 0 );
			glGenBuffers( 1, &s_Pbo );
			glBindBuffer( GL_PIXEL_PACK_BUFFER, s_Pbo );
			glBufferData( GL_PIXEL_PACK_BUFFER, sizeof( s_Pixels ), nullptr, GL_STREAM_READ );
		}
		glBindFramebuffer( GL_FRAMEBUFFER, s_Fbo );
		DrawFrameCopy( g_LastFrameCopyTex, 0, 0, W, H, false );
		glBindBuffer( GL_PIXEL_PACK_BUFFER, s_Pbo );
		glReadPixels( 0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, nullptr );
		s_Fence = glFenceSync( GL_SYNC_GPU_COMMANDS_COMPLETE, 0 );
	}

	glBindBuffer( GL_PIXEL_PACK_BUFFER, prevPack );
	glBindFramebuffer( GL_READ_FRAMEBUFFER, prevRead );
	glBindFramebuffer( GL_DRAW_FRAMEBUFFER, prevDraw );
	return pResult;
}

// webgl has no glGetTexImage and cannot tell the size of a texture
void WebGL_ReadTexture( GLuint texture, GLenum target, GLint level, GLsizei width, GLsizei height, GLenum format, GLenum type, bool bLinear, void *pData )
{
	if ( ( format != GL_BGRA && format != GL_RGBA ) || ( type != GL_UNSIGNED_BYTE && type != GL_UNSIGNED_INT_8_8_8_8_REV ) )
		return;
	static GLuint s_Fbo;
	GLint prevRead, prevPack;
	glGetIntegerv( GL_READ_FRAMEBUFFER_BINDING, &prevRead );
	glGetIntegerv( GL_PIXEL_PACK_BUFFER_BINDING, &prevPack );
	if ( !s_Fbo )
		glGenFramebuffers( 1, &s_Fbo );
	glBindFramebuffer( GL_READ_FRAMEBUFFER, s_Fbo );
	glBindBuffer( GL_PIXEL_PACK_BUFFER, 0 );
	glFramebufferTexture2D( GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, target, texture, level );
	if ( glCheckFramebufferStatus( GL_READ_FRAMEBUFFER ) == GL_FRAMEBUFFER_COMPLETE )
	{
		uint8_t *p = (uint8_t *)pData;
		glReadPixels( 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, p );
		for ( size_t i = 0; format == GL_BGRA && i < (size_t)width * height * 4; i += 4 )
			std::swap( p[i], p[i + 2] );
		uint8_t srgb[256];
		for ( int i = 0; bLinear && i < 256; i++ )
			srgb[i] = i < 1 ? 0 : (uint8_t)( 255 * ( 1.055f * powf( i / 255.0f, 1 / 2.4f ) - 0.055f ) + 0.5f );
		for ( size_t i = 0; bLinear && i < (size_t)width * height * 4; i++ )
			if ( i % 4 != 3 )
				p[i] = srgb[p[i]];
	}
	glFramebufferTexture2D( GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, target, 0, 0 );
	glBindBuffer( GL_PIXEL_PACK_BUFFER, prevPack );
	glBindFramebuffer( GL_READ_FRAMEBUFFER, prevRead );
}

static void wgl2_glBindFramebuffer( GLenum target, GLuint fb )
{
	if ( target == GL_FRAMEBUFFER || target == GL_DRAW_FRAMEBUFFER )
		g_BoundDrawFbo = fb;
	glBindFramebuffer( target, fb );
}

static void wgl2_glDrawBuffer( GLenum buf )
{
	GLenum b = buf;
	if ( g_BoundDrawFbo == 0 )
	{
		b = ( buf == GL_NONE ) ? GL_NONE : GL_BACK;
	}
	else if ( buf == GL_FRONT_LEFT || buf == GL_BACK_LEFT || buf == GL_FRONT || buf == GL_BACK )
	{
		b = GL_COLOR_ATTACHMENT0;
	}
	glDrawBuffers( 1, &b );
}

static void wgl2_glDrawBuffers( GLsizei n, const GLenum *bufs )
{
	if ( g_BoundDrawFbo == 0 )
	{
		GLenum b = ( n > 0 && bufs && bufs[0] == GL_NONE ) ? GL_NONE : GL_BACK;
		glDrawBuffers( 1, &b );
		return;
	}
	glDrawBuffers( n, bufs );
}

static void wgl2_glReadBuffer( GLenum buf )
{
	if ( buf == GL_FRONT_LEFT || buf == GL_BACK_LEFT || buf == GL_FRONT )
		buf = GL_BACK;
	glReadBuffer( buf );
}

static void wgl2_glFramebufferTexture3D( GLenum target, GLenum attachment, GLenum /*textarget*/, GLuint texture, GLint level, GLint zoffset )
{
	glFramebufferTextureLayer( target, attachment, texture, level, zoffset );
}

static void wgl2_glBeginQuery( GLenum target, GLuint id )
{
	if ( target == GL_SAMPLES_PASSED_ARB )
		target = GL_ANY_SAMPLES_PASSED;
	glBeginQuery( target, id );
}

static void wgl2_glEndQuery( GLenum target )
{
	if ( target == GL_SAMPLES_PASSED_ARB )
		target = GL_ANY_SAMPLES_PASSED;
	glEndQuery( target );
}

static void wgl2_glGetQueryObjectiv( GLuint id, GLenum pname, GLint *params )
{
	GLuint val = 0;
	glGetQueryObjectuiv( id, pname, &val );
	if ( params )
		*params = (GLint)val;
}

static GLenum wgl2_glClientWaitSync( GLsync /*sync*/, GLbitfield flags, GLuint64 /*timeout*/ )
{
	// In WebGL 2, GPU fences cannot signal inside a single JS/WASM turn.
	// Flush if requested and report signaled to prevent infinite busy-waits in CGLMQuery.
	if ( flags & GL_SYNC_FLUSH_COMMANDS_BIT )
		glFlush();
	return GL_ALREADY_SIGNALED;
}

static void wgl2_glColorMaskIndexedEXT( GLuint index, GLboolean r, GLboolean g, GLboolean b, GLboolean a )
{
	if ( index == 0 )
		wgl2_glColorMask( r, g, b, a );
}

static void wgl2_glEnableIndexedEXT( GLenum cap, GLuint index )
{
	if ( index == 0 )
		wgl2_glEnable( cap );
}

static void wgl2_glDisableIndexedEXT( GLenum cap, GLuint index )
{
	if ( index == 0 )
		wgl2_glDisable( cap );
}

static void wgl2_glGetBooleanIndexedvEXT( GLenum pname, GLuint index, GLboolean *data )
{
	if ( index == 0 )
		glGetBooleanv( pname, data );
	else if ( data )
		*data = GL_FALSE;
}

static void wgl2_noop_v( void ) {}
static void wgl2_noop_u( GLuint ) {}
static void wgl2_noop_uu( GLuint, GLuint ) {}
static void wgl2_noop_ef( GLenum, GLfloat ) {}
static void wgl2_noop_edp( GLenum, const double * ) {}
static void wgl2_noop_su( GLsizei, const GLuint * ) {}
static void wgl2_noop_sup( GLsizei, GLuint * ) {}
static void wgl2_noop_eeip( GLenum, GLenum, GLint * ) {}
static void wgl2_noop_6d( double, double, double, double, double, double ) {}
static void wgl2_noop_eesp( GLenum, GLenum, GLsizei, const void * ) {}
static void wgl2_noop_2f( GLfloat, GLfloat ) {}
static void wgl2_noop_3f( GLfloat, GLfloat, GLfloat ) {}
static void wgl2_noop_4f( GLfloat, GLfloat, GLfloat, GLfloat ) {}
static void wgl2_noop_sp( const GLshort * ) {}
static void wgl2_noop_iesp( GLint, GLenum, GLsizei, const void * ) {}
static void wgl2_noop_eusp( GLenum, GLuint, GLsizei, const GLfloat * ) {}
static void wgl2_noop_eiep( GLenum, GLint, GLenum, GLint * ) {}
static void wgl2_noop_eip( GLenum, GLint, void * ) {}
static void wgl2_noop_eieep( GLenum, GLint, GLenum, GLenum, void * ) {}
static void wgl2_noop_ue64p( GLuint, GLenum, GLuint64 * ) {}

struct GLProcEntry
{
	const char *name;
	void *fn;
};

static const GLProcEntry kWebGL2Procs[] =
{
	{ "glGetError", (void *)&glGetError },
	{ "glActiveTexture", (void *)&glActiveTexture },
	{ "glAlphaFunc", (void *)&wgl2_noop_ef },
	{ "glAttachObjectARB", (void *)&glAttachShader },
	{ "glBegin", (void *)&wgl2_noop_u },
	{ "glBindAttribLocationARB", (void *)&glBindAttribLocation },
	{ "glBindBufferARB", (void *)&wgl2_glBindBuffer },
	{ "glBindProgramARB", (void *)&wgl2_noop_uu },
	{ "glBindTexture", (void *)&wgl2_glBindTexture },
	{ "glBlendColor", (void *)&glBlendColor },
	{ "glBlendEquation", (void *)&glBlendEquation },
	{ "glBlendFunc", (void *)&glBlendFunc },
	{ "glBufferDataARB", (void *)&wgl2_glBufferData },
	{ "glBufferSubData", (void *)&wgl2_glBufferSubData },
	{ "glClear", (void *)&glClear },
	{ "glClearColor", (void *)&glClearColor },
	{ "glClearDepth", (void *)&wgl2_glClearDepth },
	{ "glClearStencil", (void *)&glClearStencil },
	{ "glClipPlane", (void *)&wgl2_noop_edp },
	{ "glColorMask", (void *)&wgl2_glColorMask },
	{ "glCompileShaderARB", (void *)&glCompileShader },
	{ "glCompressedTexImage2D", (void *)&wgl2_glCompressedTexImage2D },
	{ "glCompressedTexImage3D", (void *)&wgl2_glCompressedTexImage3D },
	{ "glCreateProgramObjectARB", (void *)&glCreateProgram },
	{ "glCreateShaderObjectARB", (void *)&glCreateShader },
	{ "glDeleteBuffersARB", (void *)&wgl2_glDeleteBuffers },
	{ "glDeleteObjectARB", (void *)&wgl2_glDeleteObjectARB },
	{ "glDeleteProgramsARB", (void *)&wgl2_noop_su },
	{ "glDeleteQueriesARB", (void *)&glDeleteQueries },
	{ "glDeleteShader", (void *)&glDeleteShader },
	{ "glDeleteTextures", (void *)&glDeleteTextures },
	{ "glDepthFunc", (void *)&glDepthFunc },
	{ "glDepthMask", (void *)&glDepthMask },
	{ "glDepthRange", (void *)&wgl2_glDepthRange },
	{ "glDetachObjectARB", (void *)&glDetachShader },
	{ "glDisable", (void *)&wgl2_glDisable },
	{ "glDisableVertexAttribArray", (void *)&wgl2_glDisableVertexAttribArray },
	{ "glDrawArrays", (void *)&wgl2_glDrawArrays },
	{ "glDrawBuffer", (void *)&wgl2_glDrawBuffer },
	{ "glDrawBuffers", (void *)&wgl2_glDrawBuffers },
	{ "glDrawRangeElements", (void *)&wgl2_glDrawRangeElements },
	{ "glDrawRangeElementsBaseVertex", (void *)&wgl2_glDrawRangeElementsBaseVertex },
	{ "glEnable", (void *)&wgl2_glEnable },
	{ "glEnableVertexAttribArray", (void *)&wgl2_glEnableVertexAttribArray },
	{ "glEnd", (void *)&wgl2_noop_v },
	{ "glFinish", (void *)&glFinish },
	{ "glFlush", (void *)&glFlush },
	{ "glFrontFace", (void *)&glFrontFace },
	{ "glGenBuffersARB", (void *)&glGenBuffers },
	{ "glGenProgramsARB", (void *)&wgl2_noop_sup },
	{ "glGenQueriesARB", (void *)&glGenQueries },
	{ "glGenTextures", (void *)&glGenTextures },
	{ "glGetBooleanv", (void *)&glGetBooleanv },
	{ "glGetCompressedTexImage", (void *)&wgl2_noop_eip },
	{ "glGetDoublev", (void *)&wgl2_glGetDoublev },
	{ "glGetFloatv", (void *)&glGetFloatv },
	{ "glGetInfoLogARB", (void *)&wgl2_glGetInfoLogARB },
	{ "glGetIntegerv", (void *)&glGetIntegerv },
	{ "glGetObjectParameterivARB", (void *)&wgl2_glGetObjectParameterivARB },
	{ "glGetProgramivARB", (void *)&wgl2_noop_eeip },
	{ "glGetString", (void *)&glGetString },
	{ "glGetTexImage", (void *)&wgl2_noop_eieep },
	{ "glGetUniformLocationARB", (void *)&glGetUniformLocation },
	{ "glIsEnabled", (void *)&wgl2_glIsEnabled },
	{ "glIsTexture", (void *)&glIsTexture },
	{ "glLinkProgramARB", (void *)&wgl2_glLinkProgram },
	{ "glMapBufferARB", (void *)&wgl2_glMapBufferARB },
	{ "glMapBufferRange", (void *)&wgl2_glMapBufferRange },
	{ "glFlushMappedBufferRange", (void *)&wgl2_glFlushMappedBufferRange },
	{ "glOrtho", (void *)&wgl2_noop_6d },
	{ "glPixelStorei", (void *)&wgl2_glPixelStorei },
	{ "glPolygonMode", (void *)&wgl2_noop_uu },
	{ "glPolygonOffset", (void *)&glPolygonOffset },
	{ "glPopAttrib", (void *)&wgl2_noop_v },
	{ "glProgramStringARB", (void *)&wgl2_noop_eesp },
	{ "glPushAttrib", (void *)&wgl2_noop_u },
	{ "glPushClientAttrib", (void *)&wgl2_noop_u },
	{ "glPopClientAttrib", (void *)&wgl2_noop_v },
	{ "glReadBuffer", (void *)&wgl2_glReadBuffer },
	{ "glScissor", (void *)&glScissor },
	{ "glShaderSourceARB", (void *)&wgl2_glShaderSource },
	{ "glStencilFunc", (void *)&glStencilFunc },
	{ "glStencilMask", (void *)&glStencilMask },
	{ "glStencilOp", (void *)&glStencilOp },
	{ "glTexCoord2f", (void *)&wgl2_noop_2f },
	{ "glTexImage2D", (void *)&wgl2_glTexImage2D },
	{ "glTexImage3D", (void *)&wgl2_glTexImage3D },
	{ "glTexParameterfv", (void *)&wgl2_glTexParameterfv },
	{ "glTexParameteri", (void *)&wgl2_glTexParameteri },
	{ "glTexSubImage2D", (void *)&wgl2_glTexSubImage2D },
	{ "glUniform1f", (void *)&glUniform1f },
	{ "glUniform1i", (void *)&glUniform1i },
	{ "glUniform1iARB", (void *)&glUniform1i },
	{ "glUniform4fv", (void *)&glUniform4fv },
	{ "glUnmapBuffer", (void *)&wgl2_glUnmapBuffer },
	{ "glUseProgram", (void *)&glUseProgram },
	{ "glVertex3f", (void *)&wgl2_noop_3f },
	{ "glVertexAttribPointer", (void *)&wgl2_glVertexAttribPointer },
	{ "glViewport", (void *)&glViewport },
	{ "glEnableClientState", (void *)&wgl2_noop_u },
	{ "glDisableClientState", (void *)&wgl2_noop_u },
	{ "glClientActiveTexture", (void *)&wgl2_noop_u },
	{ "glVertexPointer", (void *)&wgl2_noop_iesp },
	{ "glTexCoordPointer", (void *)&wgl2_noop_iesp },
	{ "glProgramEnvParameters4fvEXT", (void *)&wgl2_noop_eusp },
	{ "glColor4sv", (void *)&wgl2_noop_sp },
	{ "glStencilOpSeparate", (void *)&glStencilOpSeparate },
	{ "glStencilFuncSeparate", (void *)&glStencilFuncSeparate },
	{ "glGetTexLevelParameteriv", (void *)&wgl2_noop_eiep },
	{ "glColor4f", (void *)&wgl2_noop_4f },

	{ "glBindFramebuffer", (void *)&wgl2_glBindFramebuffer },
	{ "glBindFramebufferEXT", (void *)&wgl2_glBindFramebuffer },
	{ "glBindRenderbuffer", (void *)&glBindRenderbuffer },
	{ "glBindRenderbufferEXT", (void *)&glBindRenderbuffer },
	{ "glCheckFramebufferStatus", (void *)&glCheckFramebufferStatus },
	{ "glCheckFramebufferStatusEXT", (void *)&glCheckFramebufferStatus },
	{ "glDeleteRenderbuffers", (void *)&glDeleteRenderbuffers },
	{ "glDeleteRenderbuffersEXT", (void *)&glDeleteRenderbuffers },
	{ "glFramebufferRenderbuffer", (void *)&glFramebufferRenderbuffer },
	{ "glFramebufferRenderbufferEXT", (void *)&glFramebufferRenderbuffer },
	{ "glFramebufferTexture2D", (void *)&glFramebufferTexture2D },
	{ "glFramebufferTexture2DEXT", (void *)&glFramebufferTexture2D },
	{ "glFramebufferTexture3D", (void *)&wgl2_glFramebufferTexture3D },
	{ "glFramebufferTexture3DEXT", (void *)&wgl2_glFramebufferTexture3D },
	{ "glGenFramebuffers", (void *)&glGenFramebuffers },
	{ "glGenFramebuffersEXT", (void *)&glGenFramebuffers },
	{ "glGenRenderbuffers", (void *)&glGenRenderbuffers },
	{ "glGenRenderbuffersEXT", (void *)&glGenRenderbuffers },
	{ "glDeleteFramebuffers", (void *)&glDeleteFramebuffers },
	{ "glDeleteFramebuffersEXT", (void *)&glDeleteFramebuffers },
	{ "glBlitFramebuffer", (void *)&wgl2_glBlitFramebuffer },
	{ "glBlitFramebufferEXT", (void *)&wgl2_glBlitFramebuffer },
	{ "glRenderbufferStorageMultisample", (void *)&glRenderbufferStorageMultisample },
	{ "glRenderbufferStorageMultisampleEXT", (void *)&glRenderbufferStorageMultisample },

	{ "glGetSynciv", (void *)&glGetSynciv },
	{ "glClientWaitSync", (void *)&wgl2_glClientWaitSync },
	{ "glWaitSync", (void *)&glWaitSync },
	{ "glDeleteSync", (void *)&glDeleteSync },
	{ "glFenceSync", (void *)&glFenceSync },

	{ "glColorMaskIndexedEXT", (void *)&wgl2_glColorMaskIndexedEXT },
	{ "glEnableIndexedEXT", (void *)&wgl2_glEnableIndexedEXT },
	{ "glDisableIndexedEXT", (void *)&wgl2_glDisableIndexedEXT },
	{ "glGetBooleanIndexedvEXT", (void *)&wgl2_glGetBooleanIndexedvEXT },

	{ "glGenSamplers", (void *)&glGenSamplers },
	{ "glDeleteSamplers", (void *)&glDeleteSamplers },
	{ "glBindSampler", (void *)&glBindSampler },
	{ "glSamplerParameteri", (void *)&wgl2_glSamplerParameteri },
	{ "glSamplerParameterf", (void *)&wgl2_glSamplerParameterf },
	{ "glSamplerParameterfv", (void *)&wgl2_glSamplerParameterfv },

	{ "glGenQueries", (void *)&glGenQueries },
	{ "glDeleteQueries", (void *)&glDeleteQueries },
	{ "glBeginQuery", (void *)&wgl2_glBeginQuery },
	{ "glBeginQueryARB", (void *)&wgl2_glBeginQuery },
	{ "glEndQuery", (void *)&wgl2_glEndQuery },
	{ "glEndQueryARB", (void *)&wgl2_glEndQuery },
	{ "glQueryCounter", (void *)&wgl2_noop_uu },
	{ "glGetQueryObjectiv", (void *)&wgl2_glGetQueryObjectiv },
	{ "glGetQueryObjectivARB", (void *)&wgl2_glGetQueryObjectiv },
	{ "glGetQueryObjectuivARB", (void *)&glGetQueryObjectuiv },
	{ "glGetQueryObjectui64v", (void *)&wgl2_noop_ue64p },

	{ "glCopyBufferSubData", (void *)&glCopyBufferSubData },
	{ "glGenVertexArrays", (void *)&glGenVertexArrays },
	{ "glDeleteVertexArrays", (void *)&wgl2_glDeleteVertexArrays },
	{ "glBindVertexArray", (void *)&wgl2_glBindVertexArray },
};

extern "C" void *WasmWebGL2_GetProcAddress( const char *pszName )
{
	static bool s_bInitExt = false;
	if ( !s_bInitExt )
	{
		s_bInitExt = true;
		EnableUsefulWebGL2Extensions();
	}
	if ( !pszName )
		return nullptr;
	for ( size_t i = 0; i < sizeof( kWebGL2Procs ) / sizeof( kWebGL2Procs[0] ); ++i )
	{
		if ( strcmp( kWebGL2Procs[i].name, pszName ) == 0 )
			return kWebGL2Procs[i].fn;
	}
	return nullptr;
}

extern "C" int WasmWebGL2_HasExtension( const char *pszExt )
{
	if ( !pszExt )
		return 0;

	if ( strcmp( pszExt, "GL_EXT_framebuffer_object" ) == 0 ||
	     strcmp( pszExt, "GL_ARB_framebuffer_object" ) == 0 ||
	     strcmp( pszExt, "GL_EXT_framebuffer_blit" ) == 0 ||
	     strcmp( pszExt, "GL_EXT_framebuffer_multisample" ) == 0 ||
	     strcmp( pszExt, "GL_ARB_vertex_buffer_object" ) == 0 ||
	     strcmp( pszExt, "GL_ARB_map_buffer_range" ) == 0 ||
	     strcmp( pszExt, "GL_ARB_occlusion_query" ) == 0 ||
	     strcmp( pszExt, "GL_ARB_sync" ) == 0 ||
	     strcmp( pszExt, "GL_EXT_draw_buffers2" ) == 0 ||
	     strcmp( pszExt, "GL_ARB_uniform_buffer" ) == 0 )
	{
		return 1;
	}

	if ( strcmp( pszExt, "GL_EXT_texture_compression_s3tc" ) == 0 ||
	     strcmp( pszExt, "GL_EXT_texture_compression_dxt1" ) == 0 ||
	     strcmp( pszExt, "GL_ANGLE_texture_compression_dxt3" ) == 0 ||
	     strcmp( pszExt, "GL_ANGLE_texture_compression_dxt5" ) == 0 )
	{
		EMSCRIPTEN_WEBGL_CONTEXT_HANDLE ctx = emscripten_webgl_get_current_context();
		return ( ctx > 0 && emscripten_webgl_enable_extension( ctx, "WEBGL_compressed_texture_s3tc" ) ) ? 1 : 0;
	}

	return 0;
}
