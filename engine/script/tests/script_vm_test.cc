#include "moengine/script/script_vm.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <chrono>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/script/math_functions.h"

namespace moengine {
namespace {

using testing::AllOf;
using testing::ElementsAre;
using testing::HasSubstr;
using testing::Not;
using testing::StartsWith;

class ScriptVmTest : public testing::Test {
 protected:
  ScriptVmTest() {
    logger_.AddSink(log_);
    RegisterMathFunctions(functions_);
    functions_.Add("Test.fail", {"text"}, "",
                   [](const std::string& text) -> Status {
                     return Status(StatusCode::kNotFound, text);
                   });
    functions_.Add("Test.echo", {"value"}, "",
                   [](const ScriptValue& value) { return value; });
    functions_.Add(
        "Test.call", {"function", "value"}, "",
        [this](const ScriptFunction& function, const ScriptValue& value) {
          return vm().Call(function, {value});
        });
    functions_.Add(
        "Test.keep", {"function"}, "",
        [this](const ScriptFunction& function) { kept_.push_back(function); });
  }

  ScriptVm& vm() {
    if (!vm_) {
      options_.logger = &logger_;
      options_.load_module =
          [this](std::string_view name) -> StatusOr<std::string> {
        ++loads_;
        const auto it = modules_.find(name);
        if (it == modules_.end()) {
          return Status(StatusCode::kNotFound, "no such file");
        }
        return it->second;
      };
      vm_ = std::make_unique<ScriptVm>(functions_, options_);
    }
    return *vm_;
  }
  StatusOr<ScriptValue> Run(std::string_view code) {
    return vm().Run(code, "test.lua");
  }
  // The value of an expression, which must have no error.
  ScriptValue Eval(const std::string& expression) {
    const StatusOr<ScriptValue> value = Run("return " + expression);
    EXPECT_TRUE(value.ok()) << expression << ": " << value.status();
    return value.ok() ? *value : ScriptValue();
  }
  std::string Error(std::string_view code) {
    const StatusOr<ScriptValue> value = Run(code);
    return value.ok() ? "no error" : value.status().message();
  }

  Logger logger_;
  const std::shared_ptr<MemoryLogSink> log_ =
      std::make_shared<MemoryLogSink>(100);
  FunctionRegistry functions_;
  ScriptVm::Options options_;
  std::map<std::string, std::string, std::less<>> modules_;
  int loads_ = 0;
  std::vector<ScriptFunction> kept_;
  std::unique_ptr<ScriptVm> vm_;
};

// ---- Values ----------------------------------------------------------------

TEST_F(ScriptVmTest, ReturnsValues) {
  EXPECT_EQ(Eval("1 + 1"), ScriptValue(2));
  EXPECT_EQ(Eval("1 / 2"), ScriptValue(0.5));
  EXPECT_EQ(Eval("'a' .. 1"), ScriptValue("a1"));
  EXPECT_EQ(Eval("'a\\0b'"), ScriptValue(std::string("a\0b", 3)));
  EXPECT_EQ(Eval("1 < 2"), ScriptValue(true));
  EXPECT_TRUE(Eval("nil").is_nil());
  EXPECT_TRUE(Run("local x = 1")->is_nil());
  EXPECT_EQ(Eval("{1, 'b', {true}}"),
            ScriptValue(ScriptList{1, "b", ScriptList{true}}));
  ScriptTable table;
  table.Set("x", 1);
  table.Set("list", ScriptList{2});
  EXPECT_EQ(Eval("{x = 1, list = {2}}"), ScriptValue(table));
  EXPECT_EQ(Eval("{}"), ScriptValue(ScriptTable()));
}

TEST_F(ScriptVmTest, ValuesSurviveTheWayThere) {
  for (const char* const value :
       {"nil", "true", "7", "0.5", "'text'", "Vec2(1, 2)", "Vec3(1, 2, 3)",
        "Vec4(1, 2, 3, 4)", "Quat(0, 0, 0, 1)", "Color(1, 2, 3, 0.5)"}) {
    EXPECT_EQ(Eval("Test.echo(" + std::string(value) + ") == " + value),
              ScriptValue(true))
        << value;
  }
  EXPECT_EQ(Eval("Test.echo({a = {1, 2}}).a[2]"), ScriptValue(2));
  EXPECT_EQ(Eval("Test.echo(function(x) return x * 2 end)(4)"), ScriptValue(8));
  EXPECT_EQ(Eval("math.type(Test.echo(7))"), ScriptValue("integer"));
}

TEST_F(ScriptVmTest, RefusesValuesThatCppCannotUse) {
  EXPECT_THAT(Error("Test.echo(coroutine.create(function() end))"),
              HasSubstr("a thread cannot be used here"));
  EXPECT_THAT(Error("local t = {} t.t = t Test.echo(t)"),
              HasSubstr("contains itself"));
  EXPECT_THAT(Error("Test.echo({1, x = 2})"), HasSubstr("either a list"));
  EXPECT_THAT(Error("Test.echo({[{}] = 2})"), HasSubstr("either a list"));
  EXPECT_THAT(Error("return coroutine.create(function() end)"),
              HasSubstr("the result"));
}

TEST_F(ScriptVmTest, CallsFunctionsOfScripts) {
  ASSERT_TRUE(Run("local n = 0; Test.keep(function(a, b) "
                  "n = n + 1; return n + (a or 0) + (b or 0) end)")
                  .ok());
  EXPECT_EQ(*vm().Call(kept_[0], {10, 0.5}), ScriptValue(11.5));
  EXPECT_EQ(*vm().Call(kept_[0]), ScriptValue(2));
  // Nested: C++ calls Lua calls C++ calls Lua.
  EXPECT_EQ(Eval("Test.call(function(x) return x + 1 end, 1)"), ScriptValue(2));
  // From a coroutine.
  EXPECT_EQ(Eval("coroutine.wrap(function() return "
                 "Test.call(function(x) return x + 1 end, 1) end)()"),
            ScriptValue(2));
}

TEST_F(ScriptVmTest, FunctionsCanOutliveTheVm) {
  ASSERT_TRUE(Run("Test.keep(function() end)").ok());
  vm_.reset();
  kept_.clear();
}

TEST_F(ScriptVmTest, FunctionsAreFreedAgain) {
  ASSERT_TRUE(Run("return 0").ok());
  const auto keep_many = [&] {
    for (int i = 0; i < 100; ++i) {
      ASSERT_TRUE(Run("local big = string.rep('x', 100000) "
                      "Test.keep(function() return big end)")
                      .ok());
      kept_.clear();
    }
  };
  options_.memory_limit = 2 << 20;
  vm_.reset();
  keep_many();  // 10 MB in total.
}

TEST_F(ScriptVmTest, TablesWithAMetatableAreNotCopied) {
  EXPECT_EQ(Eval("(function() local object = setmetatable({}, {}) "
                 "return Test.echo(object) == object end)()"),
            ScriptValue(true));
  EXPECT_EQ(Eval("(function() local list = {} "
                 "return Test.echo(list) == list end)()"),
            ScriptValue(false));
  EXPECT_THAT(Error("Test.fail(setmetatable({}, {}))"),
              HasSubstr("must be a string, not object"));
}

TEST_F(ScriptVmTest, LoadsWithoutRunning) {
  const StatusOr<ScriptFunction> chunk = vm().Load("return ...", "a.lua");
  ASSERT_TRUE(chunk.ok()) << chunk.status();
  EXPECT_EQ(*vm().Call(*chunk, {7}), ScriptValue(7));
  EXPECT_THAT(vm().Load("x =", "a.lua").status().message(),
              StartsWith("a.lua:1: "));
}

TEST_F(ScriptVmTest, PropertiesOfModules) {
  double scale = 1;
  functions_.AddProperty(
      "Clock.scale", "", [&] { return scale; },
      [&](double value) -> Status {
        if (value < 0) {
          return Status(StatusCode::kInvalidArgument, "must not be negative");
        }
        scale = value;
        return OkStatus();
      });
  functions_.AddProperty("Clock.now", "", [] { return 5; });
  EXPECT_EQ(Eval("Clock.scale + Clock.now"), ScriptValue(6.0));
  ASSERT_TRUE(Run("Clock.scale = 0.5").ok());
  EXPECT_EQ(scale, 0.5);
  EXPECT_THAT(Error("Clock.scale = -1"),
              StartsWith("test.lua:1: Clock.scale: must not be negative"));
  EXPECT_THAT(Error("Clock.scale = 'x'"),
              HasSubstr("argument 1 (value) must be a number, not string"));
  EXPECT_THAT(Error("Clock.now = 1"), HasSubstr("Clock.now cannot be changed"));
  EXPECT_THAT(Error("return Clock.sclae"), HasSubstr("Clock has no \"sclae\""));
  EXPECT_THAT(Error("Clock.sclae = 1"), HasSubstr("cannot be changed"));
  EXPECT_THAT(Error("Test.fial('x')"), HasSubstr("Test has no \"fial\""));
  EXPECT_THAT(Error("return Clock()"), HasSubstr("cannot be created"));
}

// ---- Errors ----------------------------------------------------------------

TEST_F(ScriptVmTest, ErrorsSayWhere) {
  EXPECT_THAT(Error("local x = 1\nlocal y = x.a.b"),
              AllOf(StartsWith("test.lua:2: attempt to index"),
                    HasSubstr("stack traceback")));
  EXPECT_THAT(Error("local function f()\n  Test.fail('no luck')\nend\nf()"),
              AllOf(StartsWith("test.lua:2: Test.fail: no luck"),
                    HasSubstr("test.lua:4: in main chunk")));
  EXPECT_THAT(Error("x ="), StartsWith("test.lua:1: "));
  EXPECT_THAT(Error("error({})"), StartsWith("an error that is a table"));
  EXPECT_THAT(Error("error(setmetatable({}, {__tostring = function() "
                    "return 'mine' end}))"),
              StartsWith("mine"));
  EXPECT_THAT(Error("error()"), StartsWith("an error that is a nil"));
  // The VM still works.
  EXPECT_EQ(Eval("1"), ScriptValue(1));
}

TEST_F(ScriptVmTest, ChecksArguments) {
  EXPECT_THAT(Error("Test.fail()"),
              StartsWith("test.lua:1: Test.fail: argument 1 (text) must be a "
                         "string, not nil"));
  EXPECT_THAT(Error("Test.fail('a', 'b')"),
              HasSubstr("Test.fail takes at most 1 arguments, not 2"));
}

TEST_F(ScriptVmTest, ScriptsCanCatchErrors) {
  EXPECT_EQ(Eval("select(2, pcall(Test.fail, 'x'))"),
            ScriptValue("Test.fail: x"));
  EXPECT_EQ(Eval("select(2, pcall(function() Test.call(function() "
                 "error('inner', 0) end, 1) end)):match('inner')"),
            ScriptValue("inner"));
}

TEST_F(ScriptVmTest, UndeclaredVariablesAreErrors) {
  EXPECT_THAT(Error("return speeed"),
              HasSubstr("there is no variable \"speeed\""));
  EXPECT_THAT(Error("speed = 1"), HasSubstr("create it with \"local\""));
}

TEST_F(ScriptVmTest, DeepRecursionIsAnError) {
  EXPECT_THAT(Error("local function f() return 1 + f() end f()"),
              HasSubstr("stack overflow"));
  EXPECT_THAT(Error("local function f() return Test.call(f, 1) end f()"),
              HasSubstr("too many nested calls"));
  EXPECT_THAT(Error("return string.rep('(', 10000) and load(string.rep('(', "
                    "10000))()"),
              Not(HasSubstr("no error")));
  EXPECT_EQ(Eval("1"), ScriptValue(1));
}

// ---- Sandbox ---------------------------------------------------------------

TEST_F(ScriptVmTest, DangerousFunctionsAreGone) {
  for (const char* const name :
       {"io", "os", "debug", "package", "dofile", "loadfile", "loadstring",
        "collectgarbage", "warn"}) {
    EXPECT_THAT(Error("return " + std::string(name)),
                HasSubstr("there is no variable"))
        << name;
  }
  EXPECT_TRUE(Eval("string.dump").is_nil());
  EXPECT_EQ(Eval("getmetatable('')"), ScriptValue("string"));
  EXPECT_EQ(Eval("getmetatable(_G)"), ScriptValue("protected"));
  EXPECT_EQ(Eval("getmetatable(Vec3.zero)"), ScriptValue("Vec3"));
  EXPECT_THAT(Error("setmetatable(_G, {})"), HasSubstr("protected"));
}

TEST_F(ScriptVmTest, RefusesBytecode) {
  EXPECT_FALSE(Run("\x1bLua").ok());
  EXPECT_THAT(Eval("select(2, load('\\27Lua', 'x', 'b'))"),
              testing::VariantWith<std::string>(
                  HasSubstr("attempt to load a binary chunk")));
  EXPECT_EQ(Eval("load('return 1 + 1')()"), ScriptValue(2));
  EXPECT_EQ(Eval("load('return math')() == math"), ScriptValue(true));
  EXPECT_EQ(Eval("load('return x', 'c', 't', {x = 5})()"), ScriptValue(5));
  modules_["bytes"] = "\x1bLua";
  EXPECT_THAT(Error("require('bytes')"), HasSubstr("binary"));
}

TEST_F(ScriptVmTest, RefusesFinalizers) {
  EXPECT_THAT(Error("setmetatable({}, {__gc = function() end})"),
              HasSubstr("__gc"));
  // Adding it later has no effect in Lua.
  EXPECT_TRUE(Run("local m = {} setmetatable({}, m) "
                  "m.__gc = function() error('ran') end")
                  .ok());
  EXPECT_EQ(Eval("getmetatable(setmetatable({}, {__index = {1}})).__index[1]"),
            ScriptValue(1));
}

TEST_F(ScriptVmTest, StopsEndlessLoops) {
  options_.instruction_limit = 100'000;
  const StatusOr<ScriptValue> result =
      Run("local x = 0\nwhile true do\n"
          "x = x + 1 end");
  EXPECT_EQ(result.status().code(), StatusCode::kResourceExhausted);
  EXPECT_THAT(
      result.status().message(),
      AllOf(StartsWith("test.lua:"), HasSubstr("the script runs too long")));
  // Each call starts anew.
  EXPECT_TRUE(Run("for i = 1, 10000 do end").ok());
  EXPECT_TRUE(Run("for i = 1, 10000 do end").ok());
}

TEST_F(ScriptVmTest, ScriptsCannotCatchTheLimit) {
  options_.instruction_limit = 100'000;
  for (const char* const code :
       {"while true do pcall(function() while true do end end) end",
        "local function f() pcall(f) while true do end end f()",
        "while true do coroutine.wrap(function() pcall(function() "
        "while true do end end) end)() end",
        "while true do xpcall(function() while true do end end, "
        "function() while true do end end) end",
        "Test.call(function() while true do end end, 1) "
        "while true do end",
        "while true do Test.call(function() end, 1) end",
        "pcall(function() while true do end end) return 1",
        "local t = setmetatable({}, {__close = function() while true do end "
        "end}) do local x <close> = t while true do end end"}) {
    EXPECT_EQ(Run(code).status().code(), StatusCode::kResourceExhausted)
        << code;
  }
  EXPECT_EQ(Eval("1"), ScriptValue(1));
}

TEST_F(ScriptVmTest, StopsSearchesForPatterns) {
  options_.instruction_limit = 1'000'000;
  for (const std::string call :
       {"string.find(text, pattern)", "string.match(text, pattern)",
        "string.gsub(text, pattern, '')",
        "for x in string.gmatch(text, pattern) do end",
        "pcall(string.find, text, pattern)",
        "coroutine.wrap(function() string.find(text, pattern) end)()"}) {
    const StatusOr<ScriptValue> result =
        Run("local text = string.rep('a', 1000)\n"
            "local pattern = string.rep('a-', 30) .. 'b'\n" +
            call + "\nwhile true do end");
    EXPECT_EQ(result.status().code(), StatusCode::kResourceExhausted) << call;
    EXPECT_THAT(result.status().message(), StartsWith("test.lua:3:")) << call;
  }
  // Long searches that come to an end still work.
  EXPECT_EQ(Eval("#string.gsub(string.rep('ab', 100000), 'a', 'cc')"),
            ScriptValue(int64_t{300'000}));
  EXPECT_EQ(Eval("string.find(string.rep('a', 100000) .. 'b', 'b')"),
            ScriptValue(int64_t{100'001}));
}

TEST_F(ScriptVmTest, LibraryCannotRunForYears) {
  EXPECT_THAT(Error("string.rep('', 1 << 60)"), HasSubstr("repetitions"));
  EXPECT_THAT(Error("table.move({}, 1, 1 << 60, 2)"), HasSubstr("elements"));
  EXPECT_THAT(Error("table.move({}, math.mininteger, math.maxinteger, 2)"),
              HasSubstr("elements"));
  for (const char* const call : {"insert(t, 1, 1)", "remove(t, 1)", "sort(t)",
                                 "concat(t)", "unpack(t)"}) {
    EXPECT_THAT(Error("local t = setmetatable({}, {__len = function() "
                      "return 1 << 60 end}) table." +
                      std::string(call)),
                HasSubstr("__len"))
        << call;
  }
  EXPECT_EQ(Eval("table.concat(table.move({1, 2, 3}, 2, 3, 1))"),
            ScriptValue("233"));
  EXPECT_EQ(Eval("('ab'):rep(2, '-')"), ScriptValue("ab-ab"));
}

TEST_F(ScriptVmTest, LimitsTime) {
  options_.time_limit = std::chrono::milliseconds(20);
  EXPECT_EQ(Run("local s = ('x'):rep(1000000) while true do s:upper() end")
                .status()
                .code(),
            StatusCode::kResourceExhausted);
  EXPECT_EQ(Eval("1"), ScriptValue(1));
}

TEST_F(ScriptVmTest, HandlesErrorsWithXpcall) {
  EXPECT_EQ(Eval("{xpcall(function(a, b) return a + b, 3 end, print, 1, 2)}"),
            ScriptValue(ScriptList{true, 3, 3}));
  EXPECT_EQ(Eval("{xpcall(error, function(m) return m .. '!' end, 'a')}"),
            ScriptValue(ScriptList{false, "a!"}));
  EXPECT_EQ(Eval("{xpcall(error, function(m) error('b', 0) end, 'a')}"),
            ScriptValue(ScriptList{false, "b"}));
  // Across a yield.
  EXPECT_EQ(Eval("(function() local co = coroutine.wrap(function() return "
                 "xpcall(function() error(coroutine.yield(1), 0) end, "
                 "function(m) return m * 2 end) end) co() "
                 "return {co(4)} end)()"),
            ScriptValue(ScriptList{false, 8}));
}

TEST_F(ScriptVmTest, StoppedCoroutinesWorkAgain) {
  options_.instruction_limit = 100'000;
  ASSERT_TRUE(Run("local co = coroutine.wrap(function() "
                  "while true do pcall(coroutine.yield, 1) "
                  "for i = 1, 100000 do end end end) co() "
                  "Test.keep(function() return co() end)")
                  .ok());
  EXPECT_FALSE(vm().Call(kept_[0]).ok());
  EXPECT_EQ(Eval("1"), ScriptValue(1));
}

TEST_F(ScriptVmTest, LimitsMemory) {
  options_.memory_limit = 4 << 20;
  for (const char* const code :
       {"local t = {} while true do t[#t + 1] = {} end",
        "return string.rep('x', 1 << 27)",
        "local s = 'x' while true do s = s .. s end",
        "local t = {} for i = 1, 100000 do t[i] = Vec3(i, 0, 0) end"}) {
    const StatusOr<ScriptValue> result = Run(code);
    EXPECT_EQ(result.status().code(), StatusCode::kResourceExhausted) << code;
    EXPECT_LT(vm().memory_used(), size_t{5} << 20) << code;
  }
  EXPECT_THAT(Error("return string.rep('x', 1 << 27)"), HasSubstr("4 MB"));
  EXPECT_EQ(Eval("1"), ScriptValue(1));
}

TEST_F(ScriptVmTest, RunsTheSameEachTime) {
  const std::string code = R"(
      local seen = {}
      local t = {}
      for i = 1, 50 do t['name' .. i] = i end
      for name in pairs(t) do seen[#seen + 1] = name end
      -- Equal elements in a long list.
      local list = {}
      for i = 1, 500 do list[i] = {i % 3, i} end
      table.sort(list, function(a, b) return a[1] < b[1] end)
      for i = 1, 500 do seen[#seen + 1] = list[i][2] end
      for i = 1, 5 do seen[#seen + 1] = tostring(math.random()) end
      return table.concat(seen, ' '))";
  const ScriptValue first = *Run(code);
  vm_.reset();
  EXPECT_EQ(*Run(code), first);
  vm_.reset();
  options_.seed = 1;
  EXPECT_NE(*Run(code), first);
  EXPECT_THAT(Error("math.randomseed()"), HasSubstr("number expected"));
  EXPECT_EQ(Eval("(function() math.randomseed(5) local a = math.random() "
                 "math.randomseed(5) return a == math.random() end)()"),
            ScriptValue(true));
}

// Another order would mean that it depends on the time or on addresses, or
// that a new version of Lua changes what games do.
TEST_F(ScriptVmTest, VisitsNamesInAFixedOrder) {
  EXPECT_THAT(
      Eval("(function() local t = {apple = 1, pear = 2, plum = 3, "
           "fig = 4, kiwi = 5, lime = 6} local names = {} "
           "for name in pairs(t) do names[#names + 1] = name end "
           "return table.concat(names, ' ') end)()"),
      testing::VariantWith<std::string>("pear plum kiwi fig apple lime"));
}

TEST_F(ScriptVmTest, SeveralVmsAreIndependent) {
  ASSERT_TRUE(Run("string.mine = 1").ok());
  ScriptVm other(functions_, {.logger = &logger_});
  EXPECT_TRUE(other.Run("return string.mine", "x")->is_nil());
  EXPECT_FALSE(other.Run("require('a')", "x").ok());
}

// ---- Library ---------------------------------------------------------------

TEST_F(ScriptVmTest, PrintsToTheLog) {
  ASSERT_TRUE(Run("\nprint('a', 1, nil, Vec3(1, 2.5, 3))").ok());
  const std::vector<LogEntry> entries = log_->Entries();
  ASSERT_EQ(entries.size(), 1);
  EXPECT_EQ(entries[0].message, "a 1 nil Vec3(1, 2.5, 3)");
  EXPECT_EQ(entries[0].category, "script");
  ASSERT_EQ(entries[0].fields.size(), 1);
  EXPECT_EQ(entries[0].fields[0].value, "test.lua:2");
}

TEST_F(ScriptVmTest, LoadsModulesOnce) {
  modules_["scripts.board"] = "return {size = 3}";
  modules_["nothing"] = "local x = 1";
  EXPECT_EQ(Eval("require('scripts.board').size"), ScriptValue(3));
  EXPECT_EQ(Eval("require('scripts.board') == require('scripts.board')"),
            ScriptValue(true));
  EXPECT_EQ(loads_, 1);
  EXPECT_EQ(Eval("require('nothing')"), ScriptValue(true));
}

TEST_F(ScriptVmTest, ExplainsWhatIsWrongWithModules) {
  modules_["a"] = "return require('b')";
  modules_["b"] = "return require('a')";
  modules_["lib.broken"] = "\n\nerror('oh no')";
  EXPECT_THAT(Error("require('c')"),
              HasSubstr("test.lua:1: cannot load module \"c\": no such file"));
  EXPECT_THAT(Error("require('a')"), HasSubstr("module \"a\" requires itself"));
  EXPECT_THAT(Error("require('lib.broken')"),
              HasSubstr("lib/broken.lua:3: oh no"));
  modules_["lib.broken"] = "return 1";
  EXPECT_EQ(Eval("require('lib.broken')"), ScriptValue(1));
  EXPECT_FALSE(Run("require(1)").ok());
}

TEST_F(ScriptVmTest, SafeLibrariesWork) {
  EXPECT_EQ(Eval("('abc'):upper()"), ScriptValue("ABC"));
  EXPECT_EQ(Eval("table.concat({1, 2}, '-')"), ScriptValue("1-2"));
  EXPECT_EQ(Eval("utf8.len('äö')"), ScriptValue(2));
  EXPECT_EQ(Eval("math.floor(2.5)"), ScriptValue(2));
}

}  // namespace
}  // namespace moengine
