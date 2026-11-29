var hot = 50;

function rng(seed) {
    var s = seed >>> 0;
    return function () {
        s = (s + 0x6D2B79F5) >>> 0;
        var t = s;
        t = Math.imul(t ^ (t >>> 15), t | 1);
        t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
        return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
    };
}

function createStore(reducer, enhancer) {
    if (enhancer)
        return enhancer(createStore)(reducer);
    var state = reducer(undefined, { type: "@@init" });
    var listeners = [];
    return {
        getState: function () { return state; },
        dispatch: function (action) {
            state = reducer(state, action);
            for (var i = 0; i < listeners.length; i++)
                listeners[i]();
            return action;
        },
        subscribe: function (fn) {
            listeners.push(fn);
            return function () { listeners.splice(listeners.indexOf(fn), 1); };
        }
    };
}
function combineReducers(map) {
    var keys = Object.keys(map);
    return function (state, action) {
        state = state || {};
        var next = {}, changed = false;
        for (var i = 0; i < keys.length; i++) {
            var k = keys[i];
            next[k] = map[k](state[k], action);
            changed = changed || next[k] !== state[k];
        }
        return changed ? next : state;
    };
}
function compose() {
    var fns = Array.prototype.slice.call(arguments);
    return fns.reduce(function (a, b) { return function () { return a(b.apply(null, arguments)); }; });
}
function applyMiddleware() {
    var mws = Array.prototype.slice.call(arguments);
    return function (create) {
        return function (reducer) {
            var store = create(reducer);
            var dispatch = function () { throw new Error("dispatching while constructing"); };
            var api = { getState: store.getState, dispatch: function (a) { return dispatch(a); } };
            var chain = mws.map(function (m) { return m(api); });
            dispatch = compose.apply(null, chain)(store.dispatch);
            return { getState: store.getState, subscribe: store.subscribe, dispatch: dispatch };
        };
    };
}

function cart(state, action) {
    state = state || { items: {}, count: 0 };
    switch (action.type) {
    case "add": {
        var items = Object.assign({}, state.items);
        items[action.sku] = (items[action.sku] || 0) + action.n;
        return { items: items, count: state.count + action.n };
    }
    case "remove": {
        if (!state.items[action.sku])
            return state;
        var left = Object.assign({}, state.items);
        var n = left[action.sku];
        delete left[action.sku];
        return { items: left, count: state.count - n };
    }
    default:
        return state;
    }
}
function user(state, action) {
    state = state || { name: "anon", visits: 0 };
    if (action.type === "login")
        return { name: action.name, visits: state.visits + 1 };
    return state;
}
function log(state, action) {
    state = state || [];
    return action.type.charAt(0) === "@" ? state : state.concat(action.type.charAt(0));
}

function test() {
    var rand = rng(555);
    var trace = [];
    var logger = function (api) {
        return function (next) {
            return function (action) {
                var before = api.getState();
                var result = next(action);
                if (api.getState() !== before)
                    trace.push(action.type);
                return result;
            };
        };
    };
    var thunk = function (api) {
        return function (next) {
            return function (action) {
                return typeof action === "function" ? action(api.dispatch, api.getState) : next(action);
            };
        };
    };
    var batcher = function (api) {
        return function (next) {
            return function (action) {
                if (Array.isArray(action)) {
                    var last;
                    for (var i = 0; i < action.length; i++)
                        last = api.dispatch(action[i]);
                    return last;
                }
                return next(action);
            };
        };
    };
    var store = createStore(combineReducers({ cart: cart, user: user, log: log }), applyMiddleware(thunk, batcher, logger));
    var notified = 0;
    var unsub = store.subscribe(function () { notified++; });
    var skus = ["a", "b", "c", "d", "e"];
    for (var i = 0; i < 60; i++) {
        var p = rand();
        var sku = skus[Math.floor(rand() * skus.length)];
        if (p < 0.4)
            store.dispatch({ type: "add", sku: sku, n: 1 + Math.floor(rand() * 3) });
        else if (p < 0.6)
            store.dispatch({ type: "remove", sku: sku });
        else if (p < 0.7)
            store.dispatch({ type: "login", name: "u" + i });
        else if (p < 0.85)
            store.dispatch(function (dispatch, getState) {
                dispatch({ type: "add", sku: "t", n: getState().cart.count % 3 });
            });
        else
            store.dispatch([{ type: "add", sku: "z", n: 2 }, { type: "remove", sku: "z" }, { type: "noop" }]);
        if (i === 30)
            unsub();
    }
    var s = store.getState();
    var thrown = "";
    try {
        applyMiddleware(function (api) { api.dispatch({ type: "x" }); return function (n) { return n; }; })(createStore)(cart);
    } catch (e) {
        thrown = e.message;
    }
    return [JSON.stringify(s.cart), JSON.stringify(s.user), s.log.join(""), trace.length, trace.slice(0, 8).join(","), notified, thrown];
}
