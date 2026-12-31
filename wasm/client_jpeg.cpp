#include <stdio.h>
#include <stdlib.h>
#include <setjmp.h>
#include <jpeglib.h>
#include "tier0/platform.h"
#include "tier1/utlbuffer.h"
#include "imageutils.h"

struct JpegError_t
{
	jpeg_error_mgr base;
	jmp_buf context;
};

static void OnJpegError( j_common_ptr info )
{
	longjmp( ( (JpegError_t *)info->err )->context, 1 );
}

ConversionErrorType ImgUtl_ReadJPEGAsRGBA( CUtlBuffer &srcBuf, CUtlBuffer &dstBuf, int &width, int &height )
{
	jpeg_decompress_struct info;
	JpegError_t error;
	info.err = jpeg_std_error( &error.base );
	error.base.error_exit = OnJpegError;
	jpeg_create_decompress( &info );
	if ( setjmp( error.context ) )
	{
		jpeg_destroy_decompress( &info );
		return CE_ERROR_PARSING_SOURCE;
	}

	// callers that wrap memory of their own leave the put position at 0
	jpeg_mem_src( &info, (unsigned char *)srcBuf.Base(), srcBuf.TellMaxPut() ? srcBuf.TellMaxPut() : srcBuf.Size() );
	jpeg_read_header( &info, (boolean)1 );
	info.out_color_space = JCS_RGB;
	jpeg_start_decompress( &info );

	const int stride = info.output_width * 4;
	dstBuf.EnsureCapacity( stride * info.output_height );
	unsigned char *pDest = (unsigned char *)dstBuf.Base();
	while ( info.output_scanline < info.output_height )
	{
		unsigned char *pRow = pDest + info.output_scanline * stride;
		jpeg_read_scanlines( &info, &pRow, 1 );
		for ( int x = info.output_width - 1; x >= 0; x-- )
		{
			pRow[x * 4 + 3] = 255;
			pRow[x * 4 + 2] = pRow[x * 3 + 2];
			pRow[x * 4 + 1] = pRow[x * 3 + 1];
			pRow[x * 4] = pRow[x * 3];
		}
	}
	width = info.output_width;
	height = info.output_height;
	dstBuf.SeekPut( CUtlBuffer::SEEK_HEAD, stride * height );
	jpeg_finish_decompress( &info );
	jpeg_destroy_decompress( &info );
	return CE_SUCCESS;
}

bool WriteJpeg( CUtlBuffer &out, const unsigned char *pRGB, int nWide, int nTall )
{
	jpeg_compress_struct info;
	JpegError_t error;
	unsigned char *pData = NULL;
	unsigned long nSize = 0;
	info.err = jpeg_std_error( &error.base );
	error.base.error_exit = OnJpegError;
	jpeg_create_compress( &info );
	if ( setjmp( error.context ) )
	{
		jpeg_destroy_compress( &info );
		return false;
	}
	jpeg_mem_dest( &info, &pData, &nSize );
	info.image_width = nWide;
	info.image_height = nTall;
	info.input_components = 3;
	info.in_color_space = JCS_RGB;
	jpeg_set_defaults( &info );
	jpeg_set_quality( &info, 90, (boolean)1 );
	jpeg_start_compress( &info, (boolean)1 );
	while ( info.next_scanline < info.image_height )
	{
		JSAMPROW pRow = (JSAMPROW)pRGB + info.next_scanline * nWide * 3;
		jpeg_write_scanlines( &info, &pRow, 1 );
	}
	jpeg_finish_compress( &info );
	jpeg_destroy_compress( &info );
	out.Put( pData, nSize );
	free( pData );
	return true;
}
