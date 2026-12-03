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

#include <QMouseEvent>
#include <QTimer>
#include <QCursor>
#include <QWidget>
#include <QGuiApplication>
#include <QWindow>
#include "qtcompat.h"
#include "waylandpointer.h"

#include "debugging/debugging.h"


// QMouseEvent is not copyable in Qt6; keep the state we need and rebuild the event on demand.
class MouseEventState
{
	QEvent::Type m_type = QEvent::MouseMove;
	QPointF m_localPos;
	QPointF m_globalPos;
	Qt::MouseButton m_button = Qt::NoButton;
	Qt::MouseButtons m_buttons;
	Qt::KeyboardModifiers m_modifiers;
public:
	MouseEventState() = default;
	explicit MouseEventState( const QMouseEvent& event ) :
		m_type( event.type() ),
#if QT_VERSION >= QT_VERSION_CHECK( 6, 0, 0 )
		m_localPos( event.position() ),
		m_globalPos( event.globalPosition() ),
#else
		m_localPos( event.localPos() ),
		m_globalPos( event.screenPos() ),
#endif
		m_button( event.button() ),
		m_buttons( event.buttons() ),
		m_modifiers( event.modifiers() ){
	}
	QMouseEvent event() const {
#if QT_VERSION >= QT_VERSION_CHECK( 6, 0, 0 )
		return QMouseEvent( m_type, m_localPos, m_globalPos, m_button, m_buttons, m_modifiers );
#else
		return QMouseEvent( m_type, m_localPos, m_localPos, m_globalPos, m_button, m_buttons, m_modifiers );
#endif
	}
};


class DeferredMotion
{
	MouseEventState m_mouseMoveEvent;
	QTimer m_timer;
public:
	template<class Functor>
	DeferredMotion( Functor func )
	{
		m_timer.setSingleShot( true );
		m_timer.callOnTimeout( [this, func](){ func( m_mouseMoveEvent.event() ); } );
	}
	void motion( const QMouseEvent *event ){
		m_mouseMoveEvent = MouseEventState( *event );
		if( !m_timer.isActive() )
			m_timer.start();
	}
};

class DeferredMotion2
{
	MouseEventState m_mouseMoveEvent;
	const std::function<void( const QMouseEvent& )> m_func;
public:
	template<class Functor>
	DeferredMotion2( Functor func ) :
		m_func( func )
	{
	}
	void motion( const QMouseEvent& event ){
		m_mouseMoveEvent = MouseEventState( event );
	}
	void invoke(){
		m_func( m_mouseMoveEvent.event() );
	}
	typedef MemberCaller<DeferredMotion2, void(), &DeferredMotion2::invoke> InvokeCaller;
};

class DeferredMotionDelta
{
	MouseEventState m_mouseMoveEvent;
	QTimer m_timer;
	int m_delta_x = 0;
	int m_delta_y = 0;
public:
	template<class Functor>
	DeferredMotionDelta( Functor func )
	{
		m_timer.setSingleShot( true );
		m_timer.callOnTimeout( [this, func](){
			func( m_delta_x, m_delta_y, m_mouseMoveEvent.event() );
			m_delta_x = 0;
			m_delta_y = 0;
		} );
	}
	void flush(){
		m_timer.stop();
//.	?	deferred_motion( this );
	}
	void motion_delta( int x, int y, const QMouseEvent *event ){
		m_delta_x += x;
		m_delta_y += y;
		m_mouseMoveEvent = MouseEventState( *event );
		if( !m_timer.isActive() )
			m_timer.start();
	}
};

class DeferredMotionDelta2
{
	MouseEventState m_mouseMoveEvent;
	std::function<void( int, int, const QMouseEvent& )> m_func;
	int m_delta_x = 0;
	int m_delta_y = 0;
public:
	template<class Functor>
	DeferredMotionDelta2( Functor func ) :
		m_func( func )
	{
	}
	void motion_delta( int x, int y, const QMouseEvent *event ){
		m_delta_x += x;
		m_delta_y += y;
		m_mouseMoveEvent = MouseEventState( *event );
	}
	void invoke(){
		m_func( m_delta_x, m_delta_y, m_mouseMoveEvent.event() );
		m_delta_x = 0;
		m_delta_y = 0;
	}
	typedef MemberCaller<DeferredMotionDelta2, void(), &DeferredMotionDelta2::invoke> InvokeCaller;
};



class FreezePointer : public QObject
{
	QWidget* m_widget;

	//global coordinates
	QPoint m_initial_pos;
	bool m_trackingEstablished;

	// Widget's own cursor prior to freezing. The Wayland path has to restore it manually,
	// since it can't rely on releaseMouse() restoring the pre-grab cursor like the grab does.
	bool m_cursorWasSet = false;
	QCursor m_savedCursor;

	// Wayland relative pointer mode: the compositor keeps the pointer in place and only
	// reports motion deltas, so no grab or warping is involved.
	WaylandPointerLock m_waylandLock;
	bool m_waylandRelative = false;

	std::function<void(int, int, const QMouseEvent*)> m_motion_delta_function;
	std::function<void()> m_focus_out_function;
	QTimer m_rescueTimer;
	QPoint getCenter() const {
		return m_widget->mapToGlobal( m_widget->rect().center() );
	}
	void saveCursor(){
		m_cursorWasSet = m_widget->testAttribute( Qt::WA_SetCursor );
		if( m_cursorWasSet ){
			m_savedCursor = m_widget->cursor();
		}
	}
	void restoreCursor(){
		if( m_cursorWasSet ){
			m_widget->setCursor( m_savedCursor );
		} else {
			m_widget->unsetCursor();
		}
	}
	void relativeMotion( int dx, int dy ){
		// The motion callbacks still inspect modifiers and buttons, so synthesize an event
		// with the current state at the position the pointer was locked to.
		// Use the queried, not the cached, modifier state: on Wayland keyboardModifiers()
		// only changes when the next key event is processed, so it is always one key event
		// behind (e.g. still empty while Ctrl is held).
		const QPoint localPos = m_widget->mapFromGlobal( m_initial_pos );
		QMouseEvent event( QEvent::MouseMove, QPointF( localPos ), QPointF( m_initial_pos ), Qt::NoButton,
		                   QGuiApplication::mouseButtons(), QGuiApplication::queryKeyboardModifiers() );
		m_motion_delta_function( dx, dy, &event );
	}
	std::optional<QPoint> surfacePosition( const QPoint& globalPos ) const {
		QWidget* windowWidget = m_widget->window();
		QWindow* window = windowWidget ? windowWidget->windowHandle() : nullptr;
		if( !window ){
			return std::nullopt;
		}
		// QWidget/QWindow coordinates are relative to the window content; the Wayland
		// surface additionally includes the client-side decoration margins.
		const QMargins margins = window->frameMargins();
		return windowWidget->mapFromGlobal( globalPos ) + QPoint( margins.left(), margins.top() );
	}
public:
	/// Cursor position captured when the pointer was frozen; valid until the next freeze.
	QPoint initial_pos() const {
		return m_initial_pos;
	}
protected:
	bool eventFilter( QObject *obj, QEvent *event ) override {
		if( event->type() == QEvent::MouseMove ) {
			if( m_waylandRelative ){
				return QObject::eventFilter( obj, event ); // deltas come from the relative pointer
			}
			auto *mouseEvent = static_cast<QMouseEvent *>( event );
			const QPoint center = getCenter();
			/* QCursor::setPos( center ) effect may happen not immediately; suspend processing till then, otherwise start dash will happen */
			if( !m_trackingEstablished ){
				m_trackingEstablished = qt_mouse_global_pos( *mouseEvent ) == center;
				QCursor::setPos( center );
			}
			else if( qt_mouse_global_pos( *mouseEvent ) != center ){
				const QPoint delta = qt_mouse_global_pos( *mouseEvent ) - center;
				m_motion_delta_function( delta.x(), delta.y(), mouseEvent );
				QCursor::setPos( center );
			}
			// handle runaways with released buttons; FIXME: need more elegant way to persistently grab in this case
			if( !m_widget->rect().contains( mouseEvent->pos() ) ){ // bomb cursor via timer to get it back to the widget
				if( !m_rescueTimer.isActive() ){
					m_rescueTimer.disconnect(); // disconnect everything
					m_rescueTimer.callOnTimeout( [center = center](){ QCursor::setPos( center ); } );
					m_rescueTimer.start( 33 );
				}
			}
			else{
				m_rescueTimer.stop();
			}
		}
		else if( event->type() == QEvent::FocusOut ) {
			m_focus_out_function();
		}
		return QObject::eventFilter( obj, event ); // standard event processing
	}
public:
	FreezePointer() : m_widget( nullptr ){
	}

	void freeze_pointer( QWidget* widget, decltype( m_motion_delta_function ) motion_delta_function, decltype( m_focus_out_function ) focus_out_function ){
		ASSERT_MESSAGE( m_widget == nullptr, "can't freeze pointer: already frozen" );

		m_widget = widget;
		m_initial_pos = QCursor::pos();
		m_trackingEstablished = false;
		m_motion_delta_function = motion_delta_function;
		m_focus_out_function = focus_out_function;

		m_widget->installEventFilter( this );

		m_waylandRelative = WaylandPointerLock::isAvailable()
		                    && m_waylandLock.lock( m_widget,
		                                           [this]( int dx, int dy ){ relativeMotion( dx, dy ); },
		                                           [this](){ m_focus_out_function(); } );

		if( m_waylandRelative ){
			// The compositor locks the pointer in place and only reports deltas. No grab or
			// recentring is needed, which is what makes this work without pointer warp support.
			saveCursor();
			m_widget->setCursor( Qt::CursorShape::BlankCursor );
		}
		else if ( qt_is_wayland() ) {
			// Wayland only allows mouse grabs for popups. The pointer is recentred anyway,
			// so the grab can be skipped, but the blank cursor has to be set explicitly.
			// Save the widget's own cursor, as unsetCursor() would also discard a cursor
			// set by other code (e.g. the clipper tool's pointing hand cursor).
			saveCursor();
			m_widget->setCursor( Qt::CursorShape::BlankCursor );
		} else {
			m_widget->grabMouse( Qt::CursorShape::BlankCursor );
		}

		if( !m_waylandRelative ){
			/* using center for tracking for max safety */
			QCursor::setPos( getCenter() );
		}
	}

	void unfreeze_pointer( bool centerize ){
		ASSERT_MESSAGE( m_widget != nullptr, "can't unfreeze pointer: is not frozen" );

		m_rescueTimer.stop();

		const bool relativeMode = m_waylandRelative;

		if( m_waylandRelative ){
			// Ask the compositor to leave the pointer where the old warp code put it: in the
			// viewport centre for the camera, otherwise at the position it was locked at. The
			// hint works even on compositors without pointer warp support.
			m_waylandLock.unlock( surfacePosition( centerize ? getCenter() : m_initial_pos ) );
			m_waylandRelative = false;
			restoreCursor();
		}
		else if ( qt_is_wayland() ) {
			restoreCursor();
		} else {
			m_widget->releaseMouse();
		}

		m_widget->removeEventFilter( this );

		// The cursor position hint already moved the pointer; calling QCursor::setPos()
		// on a compositor without wp_pointer_warp_v1 would only log a warning and do nothing.
		if( !relativeMode || WaylandPointerLock::isPointerWarpAvailable() ){
			if( centerize )
				QCursor::setPos( getCenter() );
			else
				QCursor::setPos( m_initial_pos );
		}

		m_widget = nullptr;
	}
};





class DeferredAdjustment
{
	int m_value;
	QTimer m_timer;
public:
	template<class Functor>
	DeferredAdjustment( Functor func ) {
		m_timer.setSingleShot( true );
		m_timer.callOnTimeout( [this, func](){ func( m_value ); } );
	}
	void value_changed( int value ){
		m_value = value;
		if( !m_timer.isActive() )
			m_timer.start();
	}
};
