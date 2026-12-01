#include <caramel/validation/validator.hpp>
#include <iostream>
#include <string>

using namespace caramel;

static int passed = 0;
static int failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

using Input = Validator::Input;
using Rules = Validator::Rules;

static Validator::Result run(const Input &input, const Rules &rules) {
    return Validator::make(input, rules).validate();
}

static void test_required() {
    std::cout << "--- required ---\n";
    require(run({{"name","Alice"}},  {{"name", {"required"}}}).passes,       "present+value passes");
    require(!run({},                 {{"name", {"required"}}}).passes,       "absent fails");
    require(!run({{"name",""}},      {{"name", {"required"}}}).passes,       "empty fails");
    auto r = run({}, {{"name", {"required"}}});
    require(r.errors.has("name"), "error stored on field");
    require(!r.errors.first("name").empty(), "error message non-empty");
}

static void test_nullable() {
    std::cout << "--- nullable ---\n";
    require(run({{"x",""}},  {{"x", {"nullable","integer"}}}).passes, "empty+nullable passes integer");
    require(run({},          {{"x", {"nullable","integer"}}}).passes, "absent+nullable passes");
    require(!run({{"x","abc"}},{{"x", {"nullable","integer"}}}).passes, "non-numeric still fails");
}

static void test_string_rule() {
    std::cout << "--- string rule (no-op on string input) ---\n";
    require(run({{"s","hello"}}, {{"s", {"string"}}}).passes, "string rule passes for any value");
}

static void test_numeric() {
    std::cout << "--- numeric ---\n";
    require(run({{"n","42"}},    {{"n", {"numeric"}}}).passes,  "integer is numeric");
    require(run({{"n","3.14"}},  {{"n", {"numeric"}}}).passes,  "float is numeric");
    require(run({{"n","-7"}},    {{"n", {"numeric"}}}).passes,  "negative numeric");
    require(!run({{"n","abc"}},  {{"n", {"numeric"}}}).passes,  "letters not numeric");
    require(!run({{"n","1a"}},   {{"n", {"numeric"}}}).passes,  "mixed not numeric");
}

static void test_integer() {
    std::cout << "--- integer ---\n";
    require(run({{"n","0"}},   {{"n", {"integer"}}}).passes,  "zero passes");
    require(run({{"n","-5"}},  {{"n", {"integer"}}}).passes,  "negative int passes");
    require(!run({{"n","3.14"}},{{"n", {"integer"}}}).passes, "float fails integer");
    require(!run({{"n","abc"}}, {{"n", {"integer"}}}).passes, "letters fail integer");
}

static void test_boolean() {
    std::cout << "--- boolean ---\n";
    for (const auto &v : {"true","false","1","0","yes","no"})
        require(run({{"b",v}}, {{"b", {"boolean"}}}).passes, ("boolean: " + std::string(v)).c_str());
    require(!run({{"b","maybe"}}, {{"b", {"boolean"}}}).passes, "boolean: maybe fails");
}

static void test_email() {
    std::cout << "--- email ---\n";
    require(run({{"e","a@b.com"}},    {{"e", {"email"}}}).passes,  "valid email");
    require(run({{"e","x@y.co.uk"}},  {{"e", {"email"}}}).passes,  "subdomain email");
    require(!run({{"e","noatsign"}},   {{"e", {"email"}}}).passes,  "no @ fails");
    require(!run({{"e","@nodomain"}},  {{"e", {"email"}}}).passes,  "no local part fails");
    require(!run({{"e","x@nodot"}},    {{"e", {"email"}}}).passes,  "no dot in domain fails");
}

static void test_url() {
    std::cout << "--- url ---\n";
    require(run({{"u","https://example.com"}}, {{"u", {"url"}}}).passes, "https url");
    require(run({{"u","http://x.y"}},          {{"u", {"url"}}}).passes, "http url");
    require(!run({{"u","ftp://x.y"}},          {{"u", {"url"}}}).passes, "ftp fails");
    require(!run({{"u","example.com"}},        {{"u", {"url"}}}).passes, "no scheme fails");
}

static void test_alpha() {
    std::cout << "--- alpha / alpha_num / alpha_dash ---\n";
    require(run({{"s","AbcZ"}},  {{"s", {"alpha"}}}).passes,      "alpha: letters pass");
    require(!run({{"s","Abc1"}}, {{"s", {"alpha"}}}).passes,      "alpha: digit fails");
    require(run({{"s","Abc1"}},  {{"s", {"alpha_num"}}}).passes,  "alpha_num: letters+digits pass");
    require(!run({{"s","Abc!"}}, {{"s", {"alpha_num"}}}).passes,  "alpha_num: ! fails");
    require(run({{"s","ab_1-"}}, {{"s", {"alpha_dash"}}}).passes, "alpha_dash: dash+underscore pass");
    require(!run({{"s","ab!"}},  {{"s", {"alpha_dash"}}}).passes, "alpha_dash: ! fails");
}

static void test_min_max() {
    std::cout << "--- min / max ---\n";
    // numeric
    require(run({{"n","10"}},  {{"n", {"numeric","min:5"}}}).passes,   "numeric min pass");
    require(!run({{"n","3"}},  {{"n", {"numeric","min:5"}}}).passes,   "numeric min fail");
    require(run({{"n","10"}},  {{"n", {"numeric","max:20"}}}).passes,  "numeric max pass");
    require(!run({{"n","25"}}, {{"n", {"numeric","max:20"}}}).passes,  "numeric max fail");
    // string length
    require(run({{"s","hello"}},  {{"s", {"min:3"}}}).passes,  "str min pass");
    require(!run({{"s","hi"}},    {{"s", {"min:3"}}}).passes,  "str min fail");
    require(run({{"s","hi"}},     {{"s", {"max:5"}}}).passes,  "str max pass");
    require(!run({{"s","toolong"}},{{"s", {"max:5"}}}).passes, "str max fail");
}

static void test_between() {
    std::cout << "--- between ---\n";
    require(run({{"n","5"}},  {{"n", {"numeric","between:1,10"}}}).passes,   "between pass");
    require(!run({{"n","0"}}, {{"n", {"numeric","between:1,10"}}}).passes,   "below range fails");
    require(!run({{"n","11"}},{{"n", {"numeric","between:1,10"}}}).passes,   "above range fails");
    require(run({{"s","hey"}},{{"s", {"between:1,5"}}}).passes,              "str between pass");
    require(!run({{"s","toolong"}},{{"s", {"between:1,5"}}}).passes,         "str between fail");
}

static void test_in_not_in() {
    std::cout << "--- in / not_in ---\n";
    require(run({{"c","red"}},   {{"c", {"in:red,green,blue"}}}).passes,  "in: member passes");
    require(!run({{"c","pink"}}, {{"c", {"in:red,green,blue"}}}).passes,  "in: non-member fails");
    require(run({{"c","pink"}},  {{"c", {"not_in:red,green,blue"}}}).passes, "not_in: non-member passes");
    require(!run({{"c","red"}},  {{"c", {"not_in:red,green,blue"}}}).passes, "not_in: member fails");
}

static void test_confirmed() {
    std::cout << "--- confirmed ---\n";
    Input ok_inp = {{"pw","secret"}, {"pw_confirmation","secret"}};
    Input bad_inp= {{"pw","secret"}, {"pw_confirmation","wrong"}};
    require(run(ok_inp,  {{"pw", {"confirmed"}}}).passes,  "confirmed: match passes");
    require(!run(bad_inp,{{"pw", {"confirmed"}}}).passes,  "confirmed: mismatch fails");
    require(!run({{"pw","s"}},{{"pw", {"confirmed"}}}).passes, "confirmed: missing key fails");
}

static void test_same_different() {
    std::cout << "--- same / different ---\n";
    require(run({{"a","x"},{"b","x"}}, {{"a", {"same:b"}}}).passes,     "same: equal passes");
    require(!run({{"a","x"},{"b","y"}},{{"a", {"same:b"}}}).passes,     "same: unequal fails");
    require(run({{"a","x"},{"b","y"}}, {{"a", {"different:b"}}}).passes, "different: unequal passes");
    require(!run({{"a","x"},{"b","x"}},{{"a", {"different:b"}}}).passes, "different: equal fails");
}

static void test_starts_ends() {
    std::cout << "--- starts_with / ends_with ---\n";
    require(run({{"s","foobar"}}, {{"s", {"starts_with:foo"}}}).passes,     "starts_with: pass");
    require(!run({{"s","barfoo"}},{{"s", {"starts_with:foo"}}}).passes,     "starts_with: fail");
    require(run({{"s","foobar"}}, {{"s", {"starts_with:foo,baz"}}}).passes, "starts_with: multi pass");
    require(run({{"s","hello."}}, {{"s", {"ends_with:."}}}).passes,         "ends_with: pass");
    require(!run({{"s","hello"}}, {{"s", {"ends_with:."}}}).passes,         "ends_with: fail");
}

static void test_regex() {
    std::cout << "--- regex ---\n";
    require(run({{"s","abc123"}},  {{"s", {"regex:[a-z]+"}}}).passes,   "regex: match pass");
    require(!run({{"s","123"}},    {{"s", {"regex:^[a-z]+$"}}}).passes, "regex: no match fail");
}

static void test_present_filled() {
    std::cout << "--- present / filled ---\n";
    require(run({{"x",""}},  {{"x", {"present"}}}).passes,  "present: empty value passes");
    require(!run({},         {{"x", {"present"}}}).passes,  "present: absent fails");
    require(run({{"x","v"}}, {{"x", {"filled"}}}).passes,   "filled: non-empty passes");
    require(!run({{"x",""}}, {{"x", {"filled"}}}).passes,   "filled: empty fails");
    require(run({},          {{"x", {"filled"}}}).passes,   "filled: absent (not present) passes");
}

static void test_custom_messages() {
    std::cout << "--- custom messages ---\n";
    auto v = Validator::make(
        {}, {{"email", {"required"}}},
        {{"email.required", "Please provide your email."}}
    );
    auto r = v.validate();
    require(!r.passes, "validation fails");
    require(r.errors.first("email") == "Please provide your email.", "custom message used");
}

static void test_multiple_fields() {
    std::cout << "--- multiple fields ---\n";
    Input inp{{"email","bad"}, {"age","abc"}};
    Rules rules{{"email",{"required","email"}},{"age",{"required","integer","min:18"}}};
    auto r = Validator::make(inp, rules).validate();
    require(!r.passes, "both invalid fields fail");
    require(r.errors.has("email"), "email error present");
    require(r.errors.has("age"), "age error present");
}

static void test_validated_output() {
    std::cout << "--- validated() output ---\n";
    // Only declared fields are returned
    Input inp{{"name","Alice"},{"email","alice@x.com"},{"extra","ignored"}};
    Rules rules{{"name",{"required"}},{"email",{"required","email"}}};
    auto out = Validator::make(inp, rules).validated();
    require(out.count("name") > 0, "name in output");
    require(out.count("email") > 0, "email in output");
    require(out.count("extra") == 0, "extra NOT in output");
}

static void test_validated_throws() {
    std::cout << "--- validated() throws on failure ---\n";
    bool threw = false;
    try {
        Validator::make({}, {{"name", {"required"}}}).validated();
    } catch (const ValidationException &e) {
        threw = true;
        require(e.errors().has("name"), "exception carries errors");
    }
    require(threw, "validated() throws ValidationException");
}

static void test_size_minmax_digits() {
    std::cout << "--- size / min_digits / max_digits ---\n";
    require(run({{"n","5"}},   {{"n", {"numeric","size:5"}}}).passes,   "numeric size=5 pass");
    require(!run({{"n","4"}},  {{"n", {"numeric","size:5"}}}).passes,   "numeric size=5 fail");
    require(run({{"s","abc"}}, {{"s", {"size:3"}}}).passes,             "str size=3 pass");
    require(!run({{"s","abcd"}},{{"s", {"size:3"}}}).passes,           "str size=3 fail");
    require(run({{"n","123"}},  {{"n", {"integer","min_digits:3"}}}).passes,  "min_digits pass");
    require(!run({{"n","12"}},  {{"n", {"integer","min_digits:3"}}}).passes,  "min_digits fail");
    require(run({{"n","12"}},   {{"n", {"integer","max_digits:3"}}}).passes,  "max_digits pass");
    require(!run({{"n","1234"}},{{"n", {"integer","max_digits:3"}}}).passes, "max_digits fail");
}

static void test_accepted_declined() {
    std::cout << "--- accepted / declined ---\n";
    require(run({{"terms","yes"}},    {{"terms", {"accepted"}}}).passes, "accepted: yes passes");
    require(run({{"terms","on"}},     {{"terms", {"accepted"}}}).passes, "accepted: on passes");
    require(run({{"terms","true"}},   {{"terms", {"accepted"}}}).passes, "accepted: true passes");
    require(run({{"terms","1"}},      {{"terms", {"accepted"}}}).passes, "accepted: 1 passes");
    require(!run({{"terms","no"}},    {{"terms", {"accepted"}}}).passes, "accepted: no fails");
    require(!run({{"terms","off"}},   {{"terms", {"accepted"}}}).passes, "accepted: off fails");
    require(run({{"del","no"}},       {{"del", {"declined"}}}).passes, "declined: no passes");
    require(run({{"del","off"}},      {{"del", {"declined"}}}).passes, "declined: off passes");
    require(run({{"del","false"}},    {{"del", {"declined"}}}).passes, "declined: false passes");
    require(run({{"del","0"}},        {{"del", {"declined"}}}).passes, "declined: 0 passes");
    require(!run({{"del","yes"}},     {{"del", {"declined"}}}).passes, "declined: yes fails");
}

static void test_bail() {
    std::cout << "--- bail ---\n";
    // With bail, only the first error should be recorded per field
    auto r = run({{"age","abc"}}, {{"age", {"bail","integer","min:0"}}});
    require(!r.passes, "bail: validation fails");
    // Only 1 error message (integer fails; min should be skipped)
    require(r.errors.get("age").size() == 1, "bail: only first error recorded");
}

static void test_required_conditional() {
    std::cout << "--- required_if / required_unless / required_with / required_without ---\n";
    // required_if: age required when role == admin
    require(!run({{"role","admin"}},
                 {{"age", {"required_if:role,admin"}}}).passes,
            "required_if: absent fails when condition met");
    require(run({{"role","user"}},
                {{"age", {"required_if:role,admin"}}}).passes,
            "required_if: absent passes when condition not met");
    require(run({{"role","admin"},{"age","25"}},
                {{"age", {"required_if:role,admin"}}}).passes,
            "required_if: present passes when condition met");

    // required_unless: age required unless role == guest
    require(!run({{"role","admin"}},
                 {{"age", {"required_unless:role,guest"}}}).passes,
            "required_unless: absent fails when not excepted");
    require(run({{"role","guest"}},
                {{"age", {"required_unless:role,guest"}}}).passes,
            "required_unless: absent passes when excepted");

    // required_with: address required when city is present
    require(!run({{"city","NYC"}},
                 {{"address", {"required_with:city"}}}).passes,
            "required_with: absent fails when other present");
    require(run({},
                {{"address", {"required_with:city"}}}).passes,
            "required_with: absent passes when other absent");

    // required_without: backup required when primary is absent
    require(!run({},
                 {{"backup", {"required_without:primary"}}}).passes,
            "required_without: absent fails when other absent");
    require(run({{"primary","yes"}},
                {{"backup", {"required_without:primary"}}}).passes,
            "required_without: absent passes when other present");
}

static void test_prohibited() {
    std::cout << "--- prohibited / prohibited_if / prohibited_unless ---\n";
    require(run({},          {{"field", {"prohibited"}}}).passes, "prohibited: absent passes");
    require(run({{"field",""}},{{"field",{"prohibited"}}}).passes, "prohibited: empty passes");
    require(!run({{"field","x"}},{{"field",{"prohibited"}}}).passes, "prohibited: non-empty fails");

    // prohibited_if: field prohibited when other == value
    require(!run({{"mode","debug"},{"token","secret"}},
                 {{"token", {"prohibited_if:mode,debug"}}}).passes,
            "prohibited_if: fails when condition met");
    require(run({{"mode","prod"},{"token","secret"}},
                {{"token", {"prohibited_if:mode,debug"}}}).passes,
            "prohibited_if: passes when condition not met");

    // prohibited_unless: field prohibited unless other == value
    require(!run({{"mode","debug"},{"token","secret"}},
                 {{"token", {"prohibited_unless:mode,prod"}}}).passes,
            "prohibited_unless: fails unless condition met");
    require(run({{"mode","prod"},{"token","secret"}},
                {{"token", {"prohibited_unless:mode,prod"}}}).passes,
            "prohibited_unless: passes when condition met");
}

static void test_missing() {
    std::cout << "--- missing / missing_if / missing_unless ---\n";
    require(run({},          {{"field", {"missing"}}}).passes, "missing: absent passes");
    require(!run({{"field",""}},{{"field",{"missing"}}}).passes, "missing: present (even empty) fails");
    require(!run({{"field","x"}},{{"field",{"missing"}}}).passes, "missing: non-empty fails");

    // missing_if: must be absent when other == value
    require(!run({{"type","draft"},{"draft_id","1"}},
                 {{"draft_id", {"missing_if:type,draft"}}}).passes,
            "missing_if: fails when condition met");
    require(run({{"type","pub"},{"draft_id","1"}},
                {{"draft_id", {"missing_if:type,draft"}}}).passes,
            "missing_if: passes when condition not met");

    // missing_unless: must be absent unless other == value
    require(!run({{"type","pub"},{"draft_id","1"}},
                 {{"draft_id", {"missing_unless:type,draft"}}}).passes,
            "missing_unless: fails when not excepted");
    require(run({{"type","draft"},{"draft_id","1"}},
                {{"draft_id", {"missing_unless:type,draft"}}}).passes,
            "missing_unless: passes when excepted");
}

static void test_digits() {
    std::cout << "--- digits / digits_between ---\n";
    require(run({{"pin","1234"}}, {{"pin", {"digits:4"}}}).passes, "digits:4 exact match");
    require(!run({{"pin","123"}}, {{"pin", {"digits:4"}}}).passes, "digits:4 too short fails");
    require(!run({{"pin","12a4"}},{{"pin", {"digits:4"}}}).passes, "digits:4 non-digit fails");
    require(run({{"code","12345"}}, {{"code", {"digits_between:3,6"}}}).passes, "digits_between pass");
    require(!run({{"code","12"}},   {{"code", {"digits_between:3,6"}}}).passes, "digits_between too short");
}

static void test_gt_gte_lt_lte() {
    std::cout << "--- gt / gte / lt / lte ---\n";
    require(run({{"x","10"}},  {{"x", {"gt:5"}}}).passes,  "gt: 10>5 passes");
    require(!run({{"x","5"}},  {{"x", {"gt:5"}}}).passes,  "gt: 5>5 fails");
    require(run({{"x","5"}},   {{"x", {"gte:5"}}}).passes, "gte: 5>=5 passes");
    require(!run({{"x","4"}},  {{"x", {"gte:5"}}}).passes, "gte: 4>=5 fails");
    require(run({{"x","3"}},   {{"x", {"lt:5"}}}).passes,  "lt: 3<5 passes");
    require(!run({{"x","5"}},  {{"x", {"lt:5"}}}).passes,  "lt: 5<5 fails");
    require(run({{"x","5"}},   {{"x", {"lte:5"}}}).passes, "lte: 5<=5 passes");
    require(!run({{"x","6"}},  {{"x", {"lte:5"}}}).passes, "lte: 6<=5 fails");
}

static void test_ip_uuid_hex() {
    std::cout << "--- ip / ipv4 / ipv6 / uuid / hex_color / mac_address ---\n";
    require(run({{"addr","192.168.1.1"}},  {{"addr", {"ip"}}}).passes,   "ip: v4 passes");
    require(run({{"addr","::1"}},          {{"addr", {"ip"}}}).passes,   "ip: v6 loopback passes");
    require(!run({{"addr","999.1.1.1"}},   {{"addr", {"ip"}}}).passes,   "ip: bad v4 fails");
    require(run({{"a","10.0.0.1"}},        {{"a", {"ipv4"}}}).passes,    "ipv4: valid");
    require(!run({{"a","::1"}},            {{"a", {"ipv4"}}}).passes,    "ipv4: v6 fails");
    require(run({{"a","::1"}},             {{"a", {"ipv6"}}}).passes,    "ipv6: loopback");
    require(!run({{"a","192.168.1.1"}},    {{"a", {"ipv6"}}}).passes,    "ipv6: v4 fails");

    std::string uuid = "550e8400-e29b-41d4-a716-446655440000";
    require(run({{"id",uuid}}, {{"id", {"uuid"}}}).passes, "uuid: valid");
    require(!run({{"id","not-a-uuid"}}, {{"id", {"uuid"}}}).passes, "uuid: invalid fails");

    require(run({{"c","#fff"}},    {{"c", {"hex_color"}}}).passes, "hex_color: #RGB");
    require(run({{"c","#aabbcc"}}, {{"c", {"hex_color"}}}).passes, "hex_color: #RRGGBB");
    require(!run({{"c","#xyz"}},   {{"c", {"hex_color"}}}).passes, "hex_color: bad fails");

    require(run({{"m","AA:BB:CC:DD:EE:FF"}}, {{"m", {"mac_address"}}}).passes, "mac: colon format");
    require(run({{"m","aa-bb-cc-dd-ee-ff"}}, {{"m", {"mac_address"}}}).passes, "mac: dash format");
    require(!run({{"m","AA:BB:CC:DD:EE"}},   {{"m", {"mac_address"}}}).passes, "mac: too short fails");
}

static void test_json_ascii_case() {
    std::cout << "--- json / ascii / lowercase / uppercase ---\n";
    require(run({{"j","{\"a\":1}"}},    {{"j", {"json"}}}).passes, "json: object passes");
    require(run({{"j","[1,2,3]"}},      {{"j", {"json"}}}).passes, "json: array passes");
    require(!run({{"j","not json"}},    {{"j", {"json"}}}).passes, "json: plaintext fails");

    require(run({{"s","hello world"}},  {{"s", {"ascii"}}}).passes, "ascii: printable ASCII passes");
    require(!run({{"s","\x80\x81"}},    {{"s", {"ascii"}}}).passes, "ascii: non-ASCII fails");

    require(run({{"s","hello"}},        {{"s", {"lowercase"}}}).passes, "lowercase: pass");
    require(!run({{"s","Hello"}},       {{"s", {"lowercase"}}}).passes, "lowercase: fail");
    require(run({{"s","HELLO"}},        {{"s", {"uppercase"}}}).passes, "uppercase: pass");
    require(!run({{"s","Hello"}},       {{"s", {"uppercase"}}}).passes, "uppercase: fail");
}

static void test_misc_rules() {
    std::cout << "--- multiple_of / doesnt_start_with / doesnt_end_with / password / date ---\n";
    require(run({{"n","12"}},   {{"n", {"multiple_of:4"}}}).passes, "multiple_of:4 pass");
    require(!run({{"n","13"}},  {{"n", {"multiple_of:4"}}}).passes, "multiple_of:4 fail");

    require(run({{"s","world"}},        {{"s", {"doesnt_start_with:hello"}}}).passes, "doesnt_start_with: pass");
    require(!run({{"s","hello world"}}, {{"s", {"doesnt_start_with:hello"}}}).passes, "doesnt_start_with: fail");
    require(run({{"s","hello"}},        {{"s", {"doesnt_end_with:world"}}}).passes, "doesnt_end_with: pass");
    require(!run({{"s","hello world"}}, {{"s", {"doesnt_end_with:world"}}}).passes, "doesnt_end_with: fail");

    require(run({{"p","12345678"}},  {{"p", {"password"}}}).passes, "password: 8+ chars pass");
    require(!run({{"p","1234567"}},  {{"p", {"password"}}}).passes, "password: 7 chars fail");

    require(run({{"d","2024-01-15"}}, {{"d", {"date"}}}).passes, "date: YYYY-MM-DD pass");
    require(!run({{"d","01/15/2024"}},{{"d", {"date"}}}).passes, "date: wrong format fail");
}
int main() {
    test_required();
    test_nullable();
    test_string_rule();
    test_numeric();
    test_integer();
    test_boolean();
    test_email();
    test_url();
    test_alpha();
    test_min_max();
    test_between();
    test_in_not_in();
    test_confirmed();
    test_same_different();
    test_starts_ends();
    test_regex();
    test_present_filled();
    test_custom_messages();
    test_multiple_fields();
    test_validated_output();
    test_validated_throws();
    test_size_minmax_digits();
    test_accepted_declined();
    test_bail();
    test_required_conditional();
    test_prohibited();
    test_missing();
    test_digits();
    test_gt_gte_lt_lte();
    test_ip_uuid_hex();
    test_json_ascii_case();
    test_misc_rules();

    std::cout << "\n" << passed << " passed, " << failed << " failed\n";
    return failed > 0 ? 1 : 0;
}

// ---- New rules added 2026-12-01 ----------------------------------------

