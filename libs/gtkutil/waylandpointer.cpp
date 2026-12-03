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

#include "waylandpointer.h"

#include "gtkutil/qtcompat.h"

// The generated protocol code and the Qt Wayland native interface are only available
// where wayland-client is found by the build and Qt has the wayland platform plugin.
// Qt 6.10 is also the first version where QWindow::winId() is the wl_surface pointer
// (older versions return a synthetic id, so the surface cannot be obtained without
// private headers); it is the same version that runs native Wayland by default.
#if defined( HAVE_WAYLAND_CLIENT ) && QT_VERSION >= QT_VERSION_CHECK( 6, 10, 0 ) && QT_CONFIG( wayland )
#define NR_WAYLAND_POINTER_LOCK
#endif

#ifdef NR_WAYLAND_POINTER_LOCK

#include <QGuiApplication>
#include <QLoggingCategory>
#include <QWidget>
#include <QWindow>

#include <cstring>
#include <memory>
#include <utility>

#include <wayland-client.h>
#include "wayland/pointer-constraints-unstable-v1-client-protocol.h"
#include "wayland/relative-pointer-unstable-v1-client-protocol.h"

Q_LOGGING_CATEGORY( lcWaylandPointer, "nr.wayland.pointer", QtInfoMsg )

namespace
{

struct Globals
{
	wl_display* display = nullptr;
	zwp_pointer_constraints_v1* constraints = nullptr;
	zwp_relative_pointer_manager_v1* relativePointerManager = nullptr;
	bool pointerWarp = false;
	bool resolved = false;
};

void registryGlobal( void* data, wl_registry* registry, uint32_t name, const char* interface, uint32_t version ) {
	auto& globals = *static_cast<Globals*>( data );
	Q_UNUSED( version );

	if ( std::strcmp( interface, zwp_pointer_constraints_v1_interface.name ) == 0 ) {
		globals.constraints = static_cast<zwp_pointer_constraints_v1*>(
			wl_registry_bind( registry, name, &zwp_pointer_constraints_v1_interface, 1 ) );
	} else if ( std::strcmp( interface, zwp_relative_pointer_manager_v1_interface.name ) == 0 ) {
		globals.relativePointerManager = static_cast<zwp_relative_pointer_manager_v1*>(
			wl_registry_bind( registry, name, &zwp_relative_pointer_manager_v1_interface, 1 ) );
	} else if ( std::strcmp( interface, "wp_pointer_warp_v1" ) == 0 ) {
		// Qt's QCursor::setPos() needs this protocol; no need to bind it ourselves.
		globals.pointerWarp = true;
	}
}

void registryGlobalRemove( void*, wl_registry*, uint32_t ) {}

const wl_registry_listener registryListener = {
	registryGlobal,
	registryGlobalRemove,
};

Globals& waylandGlobals() {
	static Globals globals;

	if ( !globals.resolved && qGuiApp ) {
		globals.resolved = true;

		if ( qt_is_wayland() ) {
			if ( auto* application = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>() ) {
				globals.display = application->display();
			}

			if ( globals.display ) {
				if ( wl_registry* registry = wl_display_get_registry( globals.display ) ) {
					wl_registry_add_listener( registry, &registryListener, &globals );
					// The globals arrive on the initial roundtrip. Qt's event loop would dispatch
					// them eventually, but lock() has to know right away whether it can use them.
					wl_display_roundtrip( globals.display );
					wl_registry_destroy( registry );
				}
			}
		}

		qCDebug( lcWaylandPointer ) << "pointer constraints:" << ( globals.constraints != nullptr )
		                            << "relative pointer:" << ( globals.relativePointerManager != nullptr )
		                            << "pointer warp:" << globals.pointerWarp;
	}

	return globals;
}

} // namespace

struct WaylandPointerLockPrivate
{
	WaylandPointerLock::MotionFunction motion;
	WaylandPointerLock::LostFunction lost;

	wl_display* display = nullptr;
	wl_surface* surface = nullptr;
	zwp_locked_pointer_v1* lockedPointer = nullptr;
	zwp_relative_pointer_v1* relativePointer = nullptr;

	bool locked = false;
	double pendingX = 0;
	double pendingY = 0;
};

namespace
{

void lockedPointerLocked( void* data, zwp_locked_pointer_v1* ) {
	static_cast<WaylandPointerLockPrivate*>( data )->locked = true;
	qCDebug( lcWaylandPointer ) << "pointer locked";
}

void lockedPointerUnlocked( void* data, zwp_locked_pointer_v1* ){
	auto* state = static_cast<WaylandPointerLockPrivate*>( data );
	state->locked = false;
	qCDebug( lcWaylandPointer ) << "pointer unlocked";

	if( state->lost ){
		// Copy the callback: it is expected to end the freeze, which clears the state.
		const auto lost = state->lost;
		lost();
	}
}

const zwp_locked_pointer_v1_listener lockedPointerListener = {
	lockedPointerLocked,
	lockedPointerUnlocked,
};

void relativePointerMotion( void* data, zwp_relative_pointer_v1*, uint32_t, uint32_t,
                            wl_fixed_t dx, wl_fixed_t dy, wl_fixed_t, wl_fixed_t ) {
	auto* state = static_cast<WaylandPointerLockPrivate*>( data );
	if ( !state->motion ) {
		return;
	}

	// Deltas are fractional. Accumulate and only report whole pixels so slow movement is not lost to truncation.
	state->pendingX += wl_fixed_to_double( dx );
	state->pendingY += wl_fixed_to_double( dy );

	const int wholeX = static_cast<int>( state->pendingX );
	const int wholeY = static_cast<int>( state->pendingY );

	if ( wholeX != 0 || wholeY != 0 ) {
		state->pendingX -= wholeX;
		state->pendingY -= wholeY;
		state->motion( wholeX, wholeY );
	}
}

const zwp_relative_pointer_v1_listener relativePointerListener = {
	relativePointerMotion,
};

} // namespace

WaylandPointerLock::WaylandPointerLock() :
	m_impl( std::make_unique<WaylandPointerLockPrivate>() ) {}

WaylandPointerLock::~WaylandPointerLock(){
	// FreezePointer::unfreeze_pointer() unlocks in the normal case. If a freeze is still active,
	// release it, but not during application teardown: then the wl_display is already gone
	// and the compositor drops the lock together with the surface anyway.
	if ( ( m_impl->relativePointer || m_impl->lockedPointer ) && QCoreApplication::instance() ) {
		unlock();
	}
}

bool WaylandPointerLock::isAvailable() {
	const Globals& globals = waylandGlobals();
	return globals.constraints != nullptr && globals.relativePointerManager != nullptr;
}

bool WaylandPointerLock::isPointerWarpAvailable() {
	return waylandGlobals().pointerWarp;
}

bool WaylandPointerLock::isLocked() const {
	return m_impl->locked;
}

bool WaylandPointerLock::lock( QWidget* widget, MotionFunction motion, LostFunction lost ) {
	unlock();

	const Globals& globals = waylandGlobals();
	if ( !globals.constraints || !globals.relativePointerManager || !widget ) {
		return false;
	}

	auto* application = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
	if ( !application ) {
		return false;
	}

	wl_pointer* pointer = application->pointer();
	if ( !pointer ) {
		qCDebug( lcWaylandPointer ) << "no wl_pointer";
		return false;
	}

	QWidget* windowWidget = widget->window();
	QWindow* window = windowWidget ? windowWidget->windowHandle() : nullptr;
	if ( !window ) {
		qCDebug( lcWaylandPointer ) << "no QWindow for the widget";
		return false;
	}

	// On Qt's Wayland platform QWindow::winId() is the wl_surface pointer.
	// It is documented only as an opaque platform id, so keep the cast in one place.
	wl_surface* surface = reinterpret_cast<wl_surface*>( window->winId() );
	if ( !surface ) {
		qCDebug( lcWaylandPointer ) << "no wl_surface";
		return false;
	}

	m_impl->display = globals.display;
	m_impl->surface = surface;
	m_impl->motion = std::move( motion );
	m_impl->lost = std::move( lost );
	m_impl->pendingX = 0;
	m_impl->pendingY = 0;

	m_impl->lockedPointer = zwp_pointer_constraints_v1_lock_pointer(
		globals.constraints, surface, pointer, nullptr, ZWP_POINTER_CONSTRAINTS_V1_LIFETIME_ONESHOT );
	if ( !m_impl->lockedPointer ) {
		unlock();
		return false;
	}

	zwp_locked_pointer_v1_add_listener( m_impl->lockedPointer, &lockedPointerListener, m_impl.get() );

	m_impl->relativePointer = zwp_relative_pointer_manager_v1_get_relative_pointer(
		globals.relativePointerManager, pointer );
	if ( !m_impl->relativePointer ) {
		unlock();
		return false;
	}

	zwp_relative_pointer_v1_add_listener( m_impl->relativePointer, &relativePointerListener, m_impl.get() );

	wl_display_flush( m_impl->display );

	qCDebug( lcWaylandPointer ) << "relative pointer mode enabled";
	return true;
}

void WaylandPointerLock::unlock( const std::optional<QPoint>& surfaceHint ) {
	m_impl->motion = nullptr;
	m_impl->lost = nullptr;

	if ( m_impl->relativePointer ) {
		zwp_relative_pointer_v1_destroy( m_impl->relativePointer );
		m_impl->relativePointer = nullptr;
	}

	if ( m_impl->lockedPointer ) {
		if ( surfaceHint && m_impl->surface ) {
			qCDebug( lcWaylandPointer ) << "cursor hint:" << surfaceHint->x() << surfaceHint->y();
			zwp_locked_pointer_v1_set_cursor_position_hint( m_impl->lockedPointer,
			                                                wl_fixed_from_int( surfaceHint->x() ),
			                                                wl_fixed_from_int( surfaceHint->y() ) );
			// The hint is double-buffered; commit the state so the compositor can use it when the lock is destroyed below.
			wl_surface_commit( m_impl->surface );
		}

		zwp_locked_pointer_v1_destroy( m_impl->lockedPointer );
		m_impl->lockedPointer = nullptr;
	}

	m_impl->surface = nullptr;
	m_impl->locked = false;

	if ( m_impl->display ) {
		wl_display_flush( m_impl->display );
		m_impl->display = nullptr;
	}
}

#else // !NR_WAYLAND_POINTER_LOCK

struct WaylandPointerLockPrivate
{
};

WaylandPointerLock::WaylandPointerLock() :
	m_impl( std::make_unique<WaylandPointerLockPrivate>() ){
}

WaylandPointerLock::~WaylandPointerLock() = default;

bool WaylandPointerLock::isAvailable() {
	return false;
}

bool WaylandPointerLock::isPointerWarpAvailable() {
	return false;
}

bool WaylandPointerLock::lock( QWidget*, MotionFunction, LostFunction ) {
	return false;
}

bool WaylandPointerLock::isLocked() const {
	return false;
}

void WaylandPointerLock::unlock( const std::optional<QPoint>& ) {
}

#endif // NR_WAYLAND_POINTER_LOCK
