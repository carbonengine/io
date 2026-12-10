// Copyright © 2026 CCP ehf.

#define PY_SSIZE_T_CLEAN // Recommended by C/C++ extension tutorial in Python docs
#include <Python.h>
#include <socketmodule.h>
#include <uv.h>

#include <vector>

int PacketEatingOobDataCallback( long long descriptor, const char* data, int len, const char* OOBdata, int OOBLen )
{
	if( OOBLen == 5 && !strncmp( OOBdata, "eatme", 5 ) )
	{
		return 1;
	}
	return 0;
}

static PyObject* sockethelper_addpacketeatingcallback( PyObject* self, PyObject* args )
{
	auto* cApi = reinterpret_cast<PySocketModule_APIObject*>( PySocketModule_ImportModuleAndAPI() );
	if( !cApi )
	{
		PyErr_SetString( PyExc_RuntimeError, "Failed to import _socket module C API" );
		return nullptr;
	}
	cApi->add_oob_data_callback( PacketEatingOobDataCallback );
	Py_RETURN_TRUE;
}

static PyObject* sockethelper_removepacketeatingcallback( PyObject* self, PyObject* args )
{
	auto* cApi = reinterpret_cast<PySocketModule_APIObject*>( PySocketModule_ImportModuleAndAPI() );
	if( !cApi )
	{
		PyErr_SetString( PyExc_RuntimeError, "Failed to import _socket module C API" );
		return nullptr;
	}
	cApi->remove_oob_data_callback( PacketEatingOobDataCallback );
	Py_RETURN_TRUE;
}

// Stand-in for the per-handle context another module might hang off `uv_handle_t::data`.
// Its first member is a non-null pointer that is *not* a Python object, so code that
// mistakes it for carbon-io's `HandleData` ends up treating garbage as a socket.
struct ForeignHandleContext
{
	const void* notASocket;
	int magic;
};

static const unsigned char s_notAPyObject[64] = {};

struct ForeignHandle
{
	uv_timer_t timer{};
	ForeignHandleContext context{ s_notAPyObject, 0x464F524E }; // "FORN"
};

static std::vector<ForeignHandle*> s_foreignHandles;

static PyObject* sockethelper_addforeignuvhandle( PyObject* self, PyObject* args )
{
	int withData = 0;
	if( !PyArg_ParseTuple( args, "|p", &withData ) )
	{
		return nullptr;
	}
	auto* cApi = reinterpret_cast<PySocketModule_APIObject*>( PySocketModule_ImportModuleAndAPI() );
	if( !cApi )
	{
		PyErr_SetString( PyExc_RuntimeError, "Failed to import _socket module C API" );
		return nullptr;
	}
	uv_loop_t* loop = cApi->get_uv_loop();
	if( !loop )
	{
		PyErr_SetString( PyExc_RuntimeError, "_socket module C API returned no uv loop" );
		return nullptr;
	}

	auto* foreign = new ForeignHandle;
	int res = uv_timer_init( loop, &foreign->timer );
	if( res < 0 )
	{
		delete foreign;
		PyErr_Format( PyExc_RuntimeError, "uv_timer_init failed: %s", uv_strerror( res ) );
		return nullptr;
	}
	// A module sharing the loop owns its handles' `data` field: it is either left unset,
	// or points at that module's own bookkeeping, never at a carbon-io HandleData.
	foreign->timer.data = withData ? &foreign->context : nullptr;
	s_foreignHandles.push_back( foreign );
	Py_RETURN_NONE;
}

static PyObject* sockethelper_removeforeignuvhandles( PyObject* self, PyObject* args )
{
	for( auto* foreign : s_foreignHandles )
	{
		// The handle stays on the loop until the socket module next runs it, so free it from the close callback.
		uv_close( reinterpret_cast<uv_handle_t*>( &foreign->timer ), []( uv_handle_t* handle ) {
			delete reinterpret_cast<ForeignHandle*>( handle );
		} );
	}
	s_foreignHandles.clear();
	Py_RETURN_NONE;
}

static PyMethodDef SocketTestHelperMethods[] = {
	{ "addpacketeatingcallback", sockethelper_addpacketeatingcallback, METH_VARARGS, "Install a callback that eats oob data packets of length 5 that contain the string 'eatme'." },
	{ "removepacketeatingcallback", sockethelper_removepacketeatingcallback, METH_VARARGS, "Clean up the packet eating callback installed by 'addpacketeatingcallback'." },
	{ "addforeignuvhandle", sockethelper_addforeignuvhandle, METH_VARARGS, "addforeignuvhandle(with_data=False)\n\nRegister a non-socket uv handle on the socket module's shared uv loop, as another module sharing the loop would. If with_data is true, the handle's data points at a foreign context struct, otherwise it is NULL." },
	{ "removeforeignuvhandles", sockethelper_removeforeignuvhandles, METH_NOARGS, "Close the handles registered with 'addforeignuvhandle'." },
	{ nullptr, nullptr, 0, nullptr }
};

static struct PyModuleDef sockettesthelpermodule = {
	PyModuleDef_HEAD_INIT,
	"sockettesthelper",
	"Helper module that interacts with exposed C API functions in order to "
	"allow Python tests to cover cases that have to do with those",
	-1,
	SocketTestHelperMethods
};

PyMODINIT_FUNC PyInit_sockettesthelper( void )
{
	return PyModule_Create( &sockettesthelpermodule );
}
