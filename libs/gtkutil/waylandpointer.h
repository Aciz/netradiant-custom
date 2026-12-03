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

#pragma once

#include <QPoint>

#include <functional>
#include <memory>
#include <optional>

class QWidget;

/*
 * FPS-style relative pointer mode for Wayland, built on zwp_pointer_constraints_v1
 * (lock_pointer) and zwp_relative_pointer_v1 (relative_motion). The pointer is kept
 * in place by the compositor and only motion deltas are reported, so no cursor warping
 * (QCursor::setPos, wp_pointer_warp_v1) is needed at all.
 *
 * Only functional when the running platform is Wayland, Qt >= 6.10 and the compositor
 * advertises both protocols; everything else is a no-op and lock() returns false.
 */
class WaylandPointerLock
{
public:
	using MotionFunction = std::function<void( int dx, int dy )>;
	using LostFunction = std::function<void()>;

	WaylandPointerLock();
	~WaylandPointerLock();

	WaylandPointerLock( const WaylandPointerLock& ) = delete;
	WaylandPointerLock& operator=( const WaylandPointerLock& ) = delete;

	// True if the platform is Wayland and the compositor supports pointer locking and
	// relative pointer motion. Resolves the compositor globals on first use.
	static bool isAvailable();

	// True if the compositor advertises wp_pointer_warp_v1, i.e. QCursor::setPos() works.
	static bool isPointerWarpAvailable();

	// Requests a pointer lock on the top-level surface of \p widget and starts reporting
	// relative motion deltas to \p motion. \p lost is invoked if the compositor drops the
	// lock while it is still held. Returns false when not available; the caller is
	// expected to fall back to QCursor::setPos() based freezing.
	bool lock( QWidget* widget, MotionFunction motion, LostFunction lost );

	// Releases the lock. When \p surfaceHint is given, the compositor is asked to move
	// the pointer to that surface-local position as the lock is released. Compositors
	// that support floating pointer warps may do the same via QCursor::setPos().
	void unlock( const std::optional<QPoint>& surfaceHint = std::nullopt );

	// True while the compositor reports the pointer lock as active.
	bool isLocked() const;

private:
	std::unique_ptr<struct WaylandPointerLockPrivate> m_impl;
};
