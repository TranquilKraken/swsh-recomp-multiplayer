"""What happens at the changing room door: a question and a menu.

The order of the calls and their numbers are those of a small script of the game that does the same
(z_wr0301_i0101.amx, a book with a menu).
"""
from .game_formats import name_hash
from .pawn_script import Script

NAME = "gym_changing_room"
DOOR_EVENT = name_hash("GYM_CHANGING_ROOM_DOOR")

QUESTION = f"msg_{NAME}_question"
CHOOSE_OUTFIT = f"msg_{NAME}_choose_outfit"
WHITE_UNIFORM = f"msg_{NAME}_white_uniform"
NEVER_MIND = f"msg_{NAME}_never_mind"
CHOICES = (CHOOSE_OUTFIT, WHITE_UNIFORM, NEVER_MIND)

PLAIN_MESSAGE = 60  # the message window without a speaker
BLACK = name_hash("BLACK")
CHOSEN = 12  # where the game leaves the number of the choice, among the script's work values

# What the script tells the port, which is listening to CommandNOP: a command that does nothing in the game itself. The same
# numbers are in runtime/hle/gymoutfit.c.
BEFORE_SCREEN, AFTER_SCREEN, WHITE_UNIFORM_AGAIN = 1, 2, 3
READY = 2


def build(model):
    """The .amx file. `model`: any script of the game (see Script.build)."""
    script = Script()
    script.add_pause_function()

    with script.function("main"):
        script.load_event()
        with script.only_if(DOOR_EVENT):
            script.call("door")

    with script.function("door"):
        show_question(script)
        for number, text in enumerate(CHOICES):
            add_choice(script, number, text)
        script.native("ListMenuStart_Seq", 1, 0, 0, 1, 0)  # (returns once the player has chosen)
        script.native("MsgWinClose")

        script.native("TempWorkGet", CHOSEN)
        with script.only_if(CHOICES.index(WHITE_UNIFORM)):
            change_clothes(script, WHITE_UNIFORM_AGAIN, fade_frames=8)
        script.native("TempWorkGet", CHOSEN)
        with script.only_if(CHOICES.index(CHOOSE_OUTFIT)):
            script.call("choose outfit")

    with script.function("choose outfit"):
        # Without a port that knows this mod, the screen would change the player's own clothes: then it stays shut
        tell_port(script, BEFORE_SCREEN)
        with script.only_if(READY):
            script.native("CallDressupAnywhereEvent", 1, 0, 1)  # (returns once the player has left the screen)
            change_clothes(script, AFTER_SCREEN, fade_frames=1)  # (at once: the player still has the screen's clothes on)

    return script.build("main", model)


def tell_port(script, message):
    script.native("CommandNOP", DOOR_EVENT, message)


def change_clothes(script, message, fade_frames):
    """Tells the port about a change of clothes, and shows it on the player, behind a black screen."""
    script.native("FadeOut_", fade_frames, BLACK, 0, 1)
    script.wait_until("FadeWait_")
    tell_port(script, message)
    script.native("CallReloadPlayer")
    script.native("FadeIn_", 8, BLACK)
    script.wait_until("FadeWait_")


def show_question(script):
    script.native("MsgWin_", 0, 0, name_hash(QUESTION), PLAIN_MESSAGE, 0, 0, 0, 0, 0, 0)
    script.wait_until("IsMsgWinEnd_")


def add_choice(script, number, text):
    script.native("MsgWinEmpty_")
    script.wait_until("MsgWinLoadWait_")
    script.native("ListMenuAdd_", 0, number, name_hash(text), 0)
