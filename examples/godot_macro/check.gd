extends SceneTree

func _initialize():
    if not ClassDB.class_exists("Player"):
        quit(1)
        return
    var player = ClassDB.instantiate("Player")
    var ok = player.has_method("get_health") and player.call("get_health") == 100
    player.free()
    print("Player.get_health() == 100: ", ok)
    quit(0 if ok else 2)
