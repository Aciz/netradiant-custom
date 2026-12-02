/*
   Copyright (C) 2001-2006, William Joseph.
   All Rights Reserved.

   This file is part of GtkRadiant.

   GtkRadiant is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; either version 2 of the License, or
   (at your option) any later version.

   GtkRadiant is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
   GNU General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with GtkRadiant; if not, write to the Free Software
   Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301  USA
 */

// OpenGL widget based on GtkGLExt

#include "glwidget.h"

#include "debugging/debugging.h"

#include "igl.h"

#include <QSurfaceFormat>
#include <QCoreApplication>
#include <QOpenGLWidget>
#if QT_VERSION >= QT_VERSION_CHECK( 6, 0, 0 )
#include <QOpenGLVersionFunctionsFactory>
#endif

void ( *GLWidget_sharedContextCreated )() = 0;
void ( *GLWidget_sharedContextDestroyed )() = 0;

unsigned int g_context_count = 0;


void glwidget_context_created( QOpenGLWidget& widget ){
	globalOutputStream() << "OpenGL window configuration:"
		<< " version: " << widget.format().majorVersion() << '.' << widget.format().minorVersion()
		<< " RGBA: " << widget.format().redBufferSize() << widget.format().greenBufferSize() << widget.format().blueBufferSize() << widget.format().alphaBufferSize()
		<< " depth: " << widget.format().depthBufferSize()
		<< " swapInterval: " << widget.format().swapInterval()
		<< " samples: " << widget.format().samples()
		<< '\n';

	ASSERT_MESSAGE( widget.isValid(), "failed to create OpenGL widget" );

	if ( ++g_context_count == 1 ) {
#if QT_VERSION >= QT_VERSION_CHECK( 6, 0, 0 )
		GlobalOpenGL().funcs = QOpenGLVersionFunctionsFactory::get<QOpenGLFunctions_2_0>( widget.context() );
#else
		GlobalOpenGL().funcs = widget.context()->versionFunctions<QOpenGLFunctions_2_0>();
#endif
		ASSERT_MESSAGE( GlobalOpenGL().funcs, "failed to initializeOpenGLFunctions" );
		GlobalOpenGL().contextValid = true;

		GLWidget_sharedContextCreated();
	}
}

void glwidget_context_destroyed(){
	if ( --g_context_count == 0 ) {
		GlobalOpenGL().funcs = nullptr;
		GlobalOpenGL().contextValid = false;

		GLWidget_sharedContextDestroyed();
	}
}

/*!
   QOpenGLWidget renders into an RGBA framebuffer that Qt later composites with the rest of
   the window using its alpha channel. Sampling textures that have an alpha channel (or alpha
   blending) leaves the framebuffer alpha below 1, which is meaningless for these always-opaque
   viewports. On Wayland the window itself is composited with that alpha as well, so those
   pixels get blended a second time and the view looks washed out or overbright, especially
   under an HDR compositor.

   Force the final alpha back to 1 without touching the colour channels. Must be called at the
   end of paintGL(), after all rendering, while the widget's framebuffer is bound.
 */
void glwidget_ensure_opaque(){
	GLfloat clearColor[4];
	gl().glGetFloatv( GL_COLOR_CLEAR_VALUE, clearColor );
	gl().glColorMask( GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE );
	gl().glClearColor( 0, 0, 0, 1 );
	gl().glClear( GL_COLOR_BUFFER_BIT );
	gl().glClearColor( clearColor[0], clearColor[1], clearColor[2], clearColor[3] );
	gl().glColorMask( GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE );
}

void glwidget_setDefaultFormat(){
	QCoreApplication::setAttribute( Qt::ApplicationAttribute::AA_ShareOpenGLContexts );
	QSurfaceFormat format;
	format.setVersion( 2, 0 );
	// Wayland defaults to an OpenGL ES context, which lacks the fixed-function pipeline
	// this renderer uses - ask for desktop OpenGL explicitly.
	format.setRenderableType( QSurfaceFormat::OpenGL );
	format.setSwapInterval( 0 );
//	format.setSamples( 8 );
	QSurfaceFormat::setDefaultFormat( format );
}
