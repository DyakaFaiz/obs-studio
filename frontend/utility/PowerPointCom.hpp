#pragma once

#include <QString>

#include <windows.h>
#include <objbase.h>
#include <oleauto.h>
#include <wrl/client.h>

#include <cstdio>
#include <stdexcept>
#include <string>
#include <utility>

/* Late-bound COM helpers for driving PowerPoint through IDispatch, so no PowerPoint type library
 * or headers are needed. Used by the exporter and the live slide show controller. */
namespace PowerPointCom {

using Microsoft::WRL::ComPtr;

struct ComError : std::runtime_error {
	using std::runtime_error::runtime_error;
};

constexpr int msoTrue = -1;
constexpr int msoFalse = 0;

/* Owns a VARIANT so it is always cleared, also when an exception unwinds. */
class Variant {
	VARIANT v;

public:
	Variant() { VariantInit(&v); }
	Variant(int value)
	{
		VariantInit(&v);
		v.vt = VT_I4;
		v.lVal = value;
	}
	Variant(double value)
	{
		VariantInit(&v);
		v.vt = VT_R8;
		v.dblVal = value;
	}
	Variant(const std::wstring &value)
	{
		VariantInit(&v);
		v.vt = VT_BSTR;
		v.bstrVal = SysAllocStringLen(value.data(), (UINT)value.size());
	}
	Variant(Variant &&other) noexcept
	{
		v = other.v;
		VariantInit(&other.v);
	}
	Variant(const Variant &) = delete;
	Variant &operator=(const Variant &) = delete;
	~Variant() { VariantClear(&v); }

	VARIANT *get() { return &v; }

	ComPtr<IDispatch> ToDispatch() const
	{
		if (v.vt != VT_DISPATCH || !v.pdispVal)
			throw ComError("PowerPoint returned no object");
		return ComPtr<IDispatch>(v.pdispVal);
	}

	std::wstring ToString() const
	{
		VARIANT text;
		VariantInit(&text);
		if (FAILED(VariantChangeType(&text, &v, 0, VT_BSTR)))
			return std::wstring();

		std::wstring result(text.bstrVal ? text.bstrVal : L"", text.bstrVal ? SysStringLen(text.bstrVal) : 0);
		VariantClear(&text);
		return result;
	}

	double ToNumber() const
	{
		VARIANT number;
		VariantInit(&number);
		if (FAILED(VariantChangeType(&number, &v, 0, VT_R8)))
			return 0.0;

		const double result = number.dblVal;
		VariantClear(&number);
		return result;
	}
};

inline std::string HResultText(HRESULT hr)
{
	char text[32];
	snprintf(text, sizeof(text), "0x%08lX", (unsigned long)hr);
	return text;
}

inline DISPID LookupId(IDispatch *object, const wchar_t *name)
{
	DISPID id = 0;
	LPOLESTR lookup = const_cast<LPOLESTR>(name);
	HRESULT hr = object->GetIDsOfNames(IID_NULL, &lookup, 1, LOCALE_USER_DEFAULT, &id);
	if (FAILED(hr))
		throw ComError("PowerPoint does not know '" + QString::fromWCharArray(name).toStdString() + "' (" +
			       HResultText(hr) + ")");
	return id;
}

inline std::string DescribeFailure(const wchar_t *name, HRESULT hr, EXCEPINFO &exception)
{
	std::string message = QString::fromWCharArray(name).toStdString() + " failed (" + HResultText(hr) + ")";
	if (exception.bstrDescription)
		message += ": " + QString::fromWCharArray(exception.bstrDescription).toStdString();
	SysFreeString(exception.bstrSource);
	SysFreeString(exception.bstrDescription);
	SysFreeString(exception.bstrHelpFile);
	return message;
}

/* Calls a method or reads a property. */
template<typename... Args> Variant Invoke(IDispatch *object, const wchar_t *name, Args &&...args)
{
	const DISPID id = LookupId(object, name);

	constexpr size_t count = sizeof...(Args);
	Variant holders[count + 1] = {Variant(std::forward<Args>(args))..., Variant()};

	/* IDispatch wants the arguments in reverse order */
	VARIANT argv[count + 1];
	for (size_t i = 0; i < count; i++)
		argv[i] = *holders[count - 1 - i].get();

	DISPPARAMS params = {};
	params.cArgs = (UINT)count;
	params.rgvarg = count ? argv : nullptr;

	Variant result;
	EXCEPINFO exception = {};
	UINT argError = 0;
	HRESULT hr = object->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_METHOD | DISPATCH_PROPERTYGET, &params,
				    result.get(), &exception, &argError);
	if (FAILED(hr))
		throw ComError(DescribeFailure(name, hr, exception));

	return result;
}

template<typename... Args> ComPtr<IDispatch> GetChild(IDispatch *object, const wchar_t *name, Args &&...args)
{
	return Invoke(object, name, std::forward<Args>(args)...).ToDispatch();
}

/* Sets a property. */
template<typename Value> void Put(IDispatch *object, const wchar_t *name, Value &&value)
{
	const DISPID id = LookupId(object, name);

	Variant holder(std::forward<Value>(value));
	VARIANT argument = *holder.get();
	DISPID putId = DISPID_PROPERTYPUT;

	DISPPARAMS params = {};
	params.cArgs = 1;
	params.rgvarg = &argument;
	params.cNamedArgs = 1;
	params.rgdispidNamedArgs = &putId;

	EXCEPINFO exception = {};
	UINT argError = 0;
	HRESULT hr = object->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYPUT, &params, nullptr,
				    &exception, &argError);
	if (FAILED(hr))
		throw ComError(DescribeFailure(name, hr, exception));
}

} // namespace PowerPointCom
