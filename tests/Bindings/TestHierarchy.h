
// TestHierarchy.h

// Declares small test-only class hierarchies for verifying ToLua++ inheritance,
// tolua_super transitivity, tolua_ubox sharing, and modern C++ method qualifiers.

#pragma once





// tolua_begin
class cTestBase
{
public:
	cTestBase(void) : m_Value(10) {}
	explicit cTestBase(int a_Value) : m_Value(a_Value) {}
	virtual ~cTestBase(void) = default;

	int GetBaseTag(void) const { return 100; }
	int GetValue(void) const { return m_Value; }
	void SetValue(int a_Value) { m_Value = a_Value; }

	virtual int VirtualValue(void) const { return 1; }
	int ConstNoexceptValue(int a_Delta) const noexcept { return m_Value + a_Delta; }
	int MutableNoexceptInc(int a_Delta) noexcept { m_Value += a_Delta; return m_Value; }
	[[nodiscard]] constexpr int ConstexprDoubled(int a_X) const noexcept { return a_X * 2; }

	int AcceptsBase(const cTestBase & a_Other) const { return m_Value + a_Other.VirtualValue(); }
	int AcceptsBasePtr(cTestBase * a_Other) const { return (a_Other != nullptr) ? a_Other->VirtualValue() : -1; }

	int AcceptsInt(int a_Val) const { return a_Val; }
	double AcceptsDouble(double a_Val) const { return a_Val; }
	UInt8 AcceptsUInt8(UInt8 a_Val) const { return a_Val; }
	AString AcceptsString(const AString & a_Val) const { return a_Val; }

protected:
	int m_Value;
};



class cTestMid :
	public cTestBase
{
public:
	cTestMid(void) : cTestBase(20) {}
	explicit cTestMid(int a_Value) : cTestBase(a_Value) {}

	int GetMidTag(void) const { return 200; }
	virtual int VirtualValue(void) const override { return 2; }
	int AcceptsMid(const cTestMid & a_Other) const { return a_Other.GetMidTag() + a_Other.VirtualValue(); }
};



class cTestLeaf :
	public cTestMid
{
public:
	cTestLeaf(void) : cTestMid(30) {}
	explicit cTestLeaf(int a_Value) : cTestMid(a_Value) {}

	int GetLeafTag(void) const { return 300; }
	virtual int VirtualValue(void) const final { return 3; }
};
// tolua_end





// Deliberately exported in misordered sequence (Base -> Leaf -> Mid) inside TestBindings.pkg
// to test and demonstrate the GH #1789 tolua_super transitivity bug at runtime.
class cBadOrderBase
{
public:
	cBadOrderBase(void) = default;
	virtual ~cBadOrderBase(void) = default;
	int AcceptsBadBase(const cBadOrderBase & a_Other) const { return a_Other.GetBadTag(); }
	virtual int GetBadTag(void) const { return 10; }
};



class cBadOrderMid :
	public cBadOrderBase
{
public:
	cBadOrderMid(void) = default;
	virtual int GetBadTag(void) const override { return 20; }
};



class cBadOrderLeaf :
	public cBadOrderMid
{
public:
	cBadOrderLeaf(void) = default;
	virtual int GetBadTag(void) const final { return 30; }
};
