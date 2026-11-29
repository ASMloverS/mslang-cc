class Item {
    func __repr__(self) {
        return "item"
    }
}

values := {}

class Key {
    func __repr__(self) {
        del values[self]
        index := 0
        while index < 20000 {
            text := "this is a deliberately long temporary string that is not interned " + str(index)
            index += 1
        }
        return "key"
    }
}

key := Key()
values[key] = Item()
assert(repr(values) == "{key: item}")
print("repr mutation ok")
