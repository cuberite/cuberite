#include "Globals.h"

#include "JsonUtils.h"
#include "json/json.h"

#include <sstream>


namespace JsonUtils
{

AString WriteFastString(const Json::Value & a_Root)
{
	Json::StreamWriterBuilder Builder;
	Builder["commentStyle"] = "None";
	Builder["indentation"] = "";
	return Json::writeString(Builder, a_Root);
}





AString WriteStyledString(const Json::Value & a_Root)
{
	Json::StreamWriterBuilder Builder;
	return Json::writeString(Builder, a_Root);
}





bool ParseString(const AString & a_JsonStr, Json::Value & a_Root, AString * a_ErrorMsg)
{
	Json::CharReaderBuilder Builder;
	std::unique_ptr<Json::CharReader> Reader(Builder.newCharReader());

	const char * Doc = a_JsonStr.data();
	try
	{
		return Reader->parse(Doc, Doc + a_JsonStr.size(), &a_Root, a_ErrorMsg);
	}
	catch (const Json::Exception & Exc)
	{
		if (a_ErrorMsg != nullptr)
		{
			*a_ErrorMsg = Exc.what();
		}
		return false;
	}
}





AString SerializeSingleValueJsonObject(
	const AString & a_Key, const AString & a_Value)
{
	Json::Value root;
	root[a_Key] = a_Value;
	return JsonUtils::WriteFastString(root);
}

}  // namespace JsonUtils
